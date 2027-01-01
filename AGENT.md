# OpenWrt Fakeflow (fakeflow) Agent Instructions

## 1. Project Overview & Environment
- **Project**: openwrt-fakeflow (`fakeflow` daemon & `luci-app-fakeflow`)
- **Target Device**: OpenWrt test machine (`openwrt-dev`, IP `10.100.0.253`, Netcatty tag `root@openwrt-dev`)
- **Workspace**: `/root/hermes-workspace/coding-cat/openwrt-fakeflow`

## 2. Core Architecture & Naming Rules
- **UCI Package Name**: `fakeflow` (Daemon `PKG_NAME`), config path `/etc/config/fakeflow`. Never derive package names from directory names.
- **Standalone File Switch**: `/etc/fakeflow/allow_management` is an independent file switch, completely separate from UCI configuration.
- **Default Route Guard (`mgmt_blocked`)**: The daemon refuses to attach if the interface carries a default route (`/proc/net/route`). **Bypass**: Set environment variable `FAKEFLOW_ALLOW_MANAGEMENT=1` in the procd init script.
- **UCI Strict Whitelist**: Any unmapped option or section type in `/etc/config/fakeflow` causes validation failure and triggers a `procd` crash-loop. Keep unmapped UI toggles out of this UCI file.

## 3. `fakeflow` Technical Reference & Commands
- **Binary & Init**: `/usr/sbin/fakeflow` + `/etc/init.d/fakeflow`
- **Standard UCI Commands**:
  ```bash
  uci set fakeflow.<section>.<option>=...
  uci commit fakeflow
  ```

## 4. Development & Security Discipline
- **Direct Testing Deployment**: Push modified files directly to target paths on `openwrt-dev` and restart the service. Do not build APKs or full packages.
- **Automatic Git Commit**: Automatically run `git commit` and report the commit hash after completing code modifications.
- **Execution Safety**: Local mode; code downloads restricted to `~/hermes-workspace/coding-cat/` with prior security review.
- **Strict SSH & Netcatty Rules**: 
  - Zero access to `/root/.ssh` or key files.
  - All device interactions must go through `netcatty-mcp` (no `ssh`, `scp`, or `Netcatty.exe` bypasses).
## 5. Deployment & Release Flow
- **EROFS Image Update**: 
  - Build Machine: `root@openwrt-builder` (Netcatty)
  - Test Machine: `root@openwrt-dev` (Netcatty)
  - Use Netcatty SFTP tools (`sftp_download`/`sftp_upload`) to pull and push images between hosts via Agent. Never use SSH/SCP shell bypasses.
  - **Image Note**: 镜像名称包含 `rootfs` 的不是可刷写镜像，其不包括内核，不能用于现有测试、生产。
