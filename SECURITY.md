# Security policy

## Supported versions

Security fixes are developed against the current `main` branch. Users should report the exact release tag and OpenWrt version affected.

## Reporting a vulnerability

Please do not publish exploit details in a public issue before maintainers have had a chance to assess the report. Contact the repository maintainer privately through the GitHub profile or repository security contact. Include:

- affected tag/commit and OpenWrt release/kernel;
- configuration and interface mode needed to reproduce;
- impact and a concise reproduction description;
- logs with tokens, passwords, private keys and personal data removed.

Do not attach router backups or full configuration dumps unless sensitive values have been removed.

## Security-sensitive behavior

`injection.allow_management` is an explicit opt-in to attaching FakeFlow to the interface carrying the default route. It defaults to `0`; enabling it can disrupt remote administration. Keep this warning visible in configuration documentation and the LuCI page.
