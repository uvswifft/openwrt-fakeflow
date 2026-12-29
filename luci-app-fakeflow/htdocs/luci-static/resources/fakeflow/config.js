'use strict';
'require baseclass';

/*
 * FakeFlow 页面侧校验（豁免规则的 CIDR / 端口）。
 * 这里只做「浏览器侧提示」；最终裁判是 daemon（fakeflow check）。
 * 错误文案用英文 msgid + _()，译文见 po/zh_Hans/fakeflow.po。
 */

function cidrError(value, family) {
	var v6 = value.indexOf(':') >= 0;
	var re4 = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})(\/(\d{1,2}))?$/;
	var re6 = /^[0-9a-fA-F:]+(\/(\d{1,3}))?$/;
	var m, parts, i;

	if (v6 ? !re6.test(value) : !re4.test(value))
		return _('Invalid CIDR');
	if (v6) {
		parts = value.split('/');
		if (parts.length > 2)
			return _('Invalid CIDR');
		var addr = parts[0];
		/* 最多一个 ::；每组 1–4 位十六进制；有 :: 时显式组 ≤7，无 :: 时必须正好 8 组 */
		var dbl = addr.indexOf('::');
		if (dbl >= 0 && addr.indexOf('::', dbl + 1) >= 0)
			return _('Invalid IPv6 address');
		var groups = addr.split(':').filter(function(g) { return g !== ''; });
		if (dbl >= 0 ? groups.length > 7 : groups.length !== 8)
			return _('Invalid IPv6 address');
		for (i = 0; i < groups.length; i++)
			if (!/^[0-9a-fA-F]{1,4}$/.test(groups[i]))
				return _('Invalid IPv6 address');
		if (parts.length > 1 && +parts[1] > 128)
			return _('IPv6 prefix length must be 0–128');
	} else {
		m = re4.exec(value);
		parts = value.split('/');
		for (i = 1; i <= 4; i++)
			if (+m[i] > 255)
				return _('Each IPv4 octet must be 0–255');
		if (parts.length > 1 && +parts[1] > 32)
			return _('IPv4 prefix length must be 0–32');
	}
	if (family === 'ipv4' && v6)
		return _('This rule is IPv4-only; an IPv6 address is not allowed');
	if (family === 'ipv6' && !v6)
		return _('This rule is IPv6-only; an IPv4 address is not allowed');
	return '';
}

function portError(value) {
	var m = /^(\d{1,5})(?:-(\d{1,5}))?$/.exec(value), a, b;
	if (!m)
		return _('Port must be like 53 or 1000-2000');
	a = +m[1];
	b = m[2] ? +m[2] : a;
	if (a < 1 || a > 65535 || b < 1 || b > 65535)
		return _('Port must be within 1–65535');
	if (a > b)
		return _('Range start must not exceed range end');
	return '';
}

return baseclass.extend({
	cidrError: cidrError,
	portError: portError
});
