/* SPDX-License-Identifier: GPL-2.0-only */
#include "tcp.h"
#include "udp.h"
#include "builder.bpf.c"
/* ---- P5：自定义豁免匹配 -------------------------------------------------
 * 在“要不要发起注入”的判定处调用：规则按世代内序号 0..exempt_count-1 升序比对，
 * 先命中先结束。命中后不建 request、不占额度、不改 TFO、不计 TFO/UDP 计数，
 * 只记 skip_exempt，原包原样放行。
 * 四元组按报文方向取：ingress 的源 = 对端(remote)，egress 的源 = 本端(local)。
 * 全部循环常量边界 + 展开，栈上只有标量，便于老 verifier 定界。 */
static __always_inline int exempt_addr(const __u8 *addr,const struct ff_exempt_addr *a) {
    /* 掩码比较：地址原样 memcpy 成两个字，与掩码按位与后必须全等。
     * 不做逐字节循环——那会把 verifier 的搜索空间撑爆（真机 OOM 实测）。 */
    __u64 hi, lo;
    __builtin_memcpy(&hi,addr,8);
    __builtin_memcpy(&lo,addr+8,8);
    return !((((hi^a->hi)&a->mhi)|((lo^a->lo)&a->mlo)));
}
/* 空列表 = 任意；否则命中任一区间即可。端口是主机序数值（parse 已按数值读入）。 */
static __always_inline int exempt_port(__u16 port,const __u16 *lo,const __u16 *hi,__u32 n) {
    if(!n) return 1;
#pragma unroll
    for(int i=0;i<FF_EXEMPT_VALUES;i++) {
        if((__u32)i>=n) break;
        if(port>=lo[i] && port<=hi[i]) return 1;
    }
    return 0;
}
static __attribute__((__noinline__)) int exempt_rule(struct ff_exempt_rule *r,struct packet *p,int in) {
    __u32 dir=in?FF_EX_DIR_INGRESS:FF_EX_DIR_EGRESS;
    if(r->dir!=FF_EX_DIR_BOTH && r->dir!=dir) return 0;
    __u32 fam=p->key.family==4?FF_EX_FAM_IPV4:FF_EX_FAM_IPV6;
    if(r->family!=FF_EX_FAM_ANY && r->family!=fam) return 0;
    __u32 l4=p->key.protocol==6?FF_EX_L4_TCP:p->key.protocol==17?FF_EX_L4_UDP:0;
    if(!l4 || (r->l4!=FF_EX_L4_ANY && r->l4!=l4)) return 0;
    const __u8 *src=in?p->key.remote:p->key.local;
    const __u8 *dst=in?p->key.local:p->key.remote;
    __u16 sport=in?p->key.remote_port:p->key.local_port;
    __u16 dport=in?p->key.local_port:p->key.remote_port;
    if(r->src_count) {
        int hit=0;
#pragma unroll
        for(int i=0;i<FF_EXEMPT_VALUES;i++) {
            if((__u32)i>=r->src_count) break;
            if(exempt_addr(src,&r->src[i])) {hit=1;break;}
        }
        if(!hit) return 0;
    }
    if(r->dst_count) {
        int hit=0;
#pragma unroll
        for(int i=0;i<FF_EXEMPT_VALUES;i++) {
            if((__u32)i>=r->dst_count) break;
            if(exempt_addr(dst,&r->dst[i])) {hit=1;break;}
        }
        if(!hit) return 0;
    }
    if(r->sport_count && !exempt_port(sport,r->sport_lo,r->sport_hi,r->sport_count)) return 0;
    if(r->dport_count && !exempt_port(dport,r->dport_lo,r->dport_hi,r->dport_count)) return 0;
    return 1;
}
static __attribute__((__noinline__)) int exempt(struct packet *p,struct ff_config *c,int in) {
    if(!c->exemptions || !c->exempt_count) return 0;
    __u32 gen=c->generation;
    /* 32 条规则不展开：全展开会让程序指令数上 10 万级，160 MiB 的路由器在 verifier
     * 阶段就 OOM（真机实测）。改用有界循环，迭代上限常量可见，6.12 verifier 支持。 */
    for(int i=0;i<FF_EXEMPT;i++) {
        if((__u32)i>=c->exempt_count) break;
        __u32 key=FF_EXEMPT_KEY(gen,(__u32)i);
        struct ff_exempt_rule *r=bpf_map_lookup_elem(&exemptions,&key);
        if(!r) continue;
        if(exempt_rule(r,p,in)) return 1;
    }
    return 0;
}
static __always_inline int reserve(struct ff_interface *iface,struct ff_config *c,__u64 now) {
    __u32 slot=iface->slot;
    struct ff_budget *b=bpf_map_lookup_elem(&budgets,&slot);
    if(!b) return 0;
    int ok=0;
    bpf_spin_lock(&b->lock);
    if(!b->at) {b->tokens=(__u64)c->burst*FF_NS;b->at=now;}
    __u64 elapsed=now-b->at;
    __u64 limit=(__u64)c->burst*FF_NS, tokens=limit;
    if(c->rate && elapsed<=limit/c->rate) tokens=b->tokens+elapsed*c->rate;
    if(tokens>limit) tokens=limit;
    b->at=now;b->tokens=tokens;
    if(tokens>=(__u64)c->repeat*FF_NS) {b->tokens-=(__u64)c->repeat*FF_NS;ok=1;}
    bpf_spin_unlock(&b->lock);
    if(!ok) stat(FF_RATE_LIMITED);
    return ok;
}
static __attribute__((__noinline__)) int emit(struct __sk_buff *skb,struct ff_interface *iface,struct ff_config *c,int reverse,__u32 remote_ttl) {
    __u64 now=bpf_ktime_get_ns();__u32 ttl=c->ttl,z=0;
    if(c->estimate_hops && remote_ttl) {
        __u32 initial=remote_ttl<=64?64:remote_ttl<=128?128:255;
        __u32 hops=initial-remote_ttl;
        __u32 dynamic=hops*c->percent/100;
        if(dynamic>ttl) ttl=dynamic;
        if(ttl>=hops) {stat(FF_SKIP_NEAR);return 0;}
    } else if(!remote_ttl) stat(FF_TTL_UNKNOWN);
    if(!reserve(iface,c,now)) return 0;
    __u64 *seq=bpf_map_lookup_elem(&sequence,&z);
    if(!seq) return 0;
    __u32 saved[5];
    saved[0]=skb->cb[0];saved[1]=skb->cb[1];saved[2]=skb->cb[2];
    saved[3]=skb->cb[3];saved[4]=skb->cb[4];
    for(int i=0;i<8;i++) {
        if(i>=c->repeat) break;
        if(!alive(bpf_ktime_get_ns()))break;
        stat(FF_ATTEMPT);
        __u64 id=__sync_fetch_and_add(seq,1)+1;
        struct ff_request r={.expires=now+FF_REQUEST_NS,.ifindex=skb->ifindex,
            .ifgen=iface->generation,.config_gen=c->generation,.mode=iface->mode,
            .reverse=reverse,.ttl=ttl};
        __builtin_memcpy(r.saved_cb,saved,sizeof(saved));
        if(bpf_map_update_elem(&requests,&id,&r,BPF_NOEXIST)) {stat(FF_MAP_FAILED);continue;}
        skb->cb[0]=id;skb->cb[1]=id>>32;
        long rc=bpf_clone_redirect(skb,iface->builder,0);
        skb->cb[0]=saved[0];skb->cb[1]=saved[1];
        struct ff_request *result=bpf_map_lookup_elem(&requests,&id);
        if(rc) stat(FF_CLONE_FAILED);
        else if(result && result->state==3) stat(FF_SUBMIT_OK);
        else if(!result || result->state!=1) stat(FF_BUILD_FAILED);
        bpf_map_delete_elem(&requests,&id);
    }
    return 0;
}
static __always_inline int observe(struct __sk_buff *skb,int in) {
    __u64 id=((__u64)skb->cb[1]<<32)|skb->cb[0];
    struct ff_request *r=bpf_map_lookup_elem(&requests,&id);
    if(r && r->state==2 && r->ifindex==skb->ifindex && !in) {
        __u32 idx=skb->ifindex;
        struct ff_interface *iface=bpf_map_lookup_elem(&interfaces,&idx);
        /* 这里绝不能 DROP：skb->cb 是内核里被多个子系统复用的字段，真实网卡上
         * 可能撞上历史残留的 id。曾经返回 TC_ACT_SHOT，等于随机丢弃管理流量。 */
        if(!iface || iface->generation!=r->ifgen || __sync_val_compare_and_swap(&r->state,2,3)!=2) return TC_ACT_UNSPEC;
        skb->cb[0]=r->saved_cb[0];skb->cb[1]=r->saved_cb[1];
        skb->cb[2]=r->saved_cb[2];skb->cb[3]=r->saved_cb[3];skb->cb[4]=r->saved_cb[4];
        stat(FF_INTERNAL);return TC_ACT_UNSPEC;
    }
    __u64 now=bpf_ktime_get_ns();
    if(!alive(now)) {stat(FF_LEASE_EXPIRED);return TC_ACT_UNSPEC;}
    struct ff_config *c=configuration();
    __u32 idx=skb->ifindex;
    struct ff_interface *iface=bpf_map_lookup_elem(&interfaces,&idx);
    if(!c || !iface) return TC_ACT_UNSPEC;
    struct packet p={};
    if(parse(skb,iface,in,&p)) {stat(FF_SKIP_LAYOUT);return TC_ACT_UNSPEC;}
    /* 运行模式：被禁用的协议族完全不处理——不进豁免判定、不计数、不占额度。 */
    if((c->mode==FF_MODE_IPV4 && p.key.family==6) ||
       (c->mode==FF_MODE_IPV6 && p.key.family==4)) return TC_ACT_UNSPEC;
    /* 自定义豁免：先命中先结束；命中即完全绕过（不建 request、不改 TFO）。 */
    if(exempt(&p,c,in)) {stat(FF_SKIP_EXEMPT);return TC_ACT_UNSPEC;}
    if(!remote_allowed(&p,c)) {stat(FF_SKIP_PRIVATE);return TC_ACT_UNSPEC;}
    __u32 remote_ttl=0;int trigger=0;
    if(p.key.protocol==6 && c->tcp_enabled) trigger=tcp_trigger(skb,&p,c,in,now,&remote_ttl);
    else if(p.key.protocol==17 && c->udp_enabled) trigger=udp_trigger(&p,c,in,now,&remote_ttl);
    if(trigger) emit(skb,iface,c,in,remote_ttl);
    return TC_ACT_UNSPEC;
}
SEC("tc") int ff_ingress(struct __sk_buff *skb) {return observe(skb,1);}
SEC("tc") int ff_egress(struct __sk_buff *skb) {return observe(skb,0);}
char LICENSE[] SEC("license")="GPL";
