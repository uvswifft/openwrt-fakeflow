# Contributing

## Before changing code

- Keep daemon configuration in the strict UCI schema at `/etc/config/fakeflow`; update the parser, default config, LuCI field and documentation together when adding an option.
- Keep user-facing JavaScript strings in English and update both `po/templates/fakeflow.pot` and `po/zh_Hans/fakeflow.po`.
- Preserve the management-route guard default: `injection.allow_management` must default to `0`.

## Local checks

Run:

```sh
./scripts/check.sh
```

The check requires Node.js and a POSIX shell. It checks shell/JavaScript syntax, source contracts, and LuCI option wiring. It does not compile the OpenWrt daemon or exercise eBPF/TC on a router.

For daemon changes, build in an OpenWrt 25.x build tree with the required BPF toolchain, libuci, libbpf and target dependencies. Device behavior must be checked on a supported OpenWrt test system before claiming runtime verification.

## Pull requests

- Explain user-visible behavior and configuration changes.
- Include the exact checks run and their results.
- Call out any unverified device or kernel behavior.
- Do not commit credentials, device exports, private keys, or production configuration.
