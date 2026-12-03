# Security Policy

## Reporting a Vulnerability

If you discover a security vulnerability in **Prism**, please report it privately using **GitHub Private Vulnerability Reporting**:

1. Go to the **Security** tab of this repository.
2. Click **Report a vulnerability**.
3. Include steps to reproduce, affected Prism version (`Setup.exe` or `Portable.zip`), and any relevant logs or crash dumps.

Please **do not** open a public GitHub Issue for security vulnerabilities.

## Privacy & Binary Integrity

- **Zero Telemetry:** Prism does not collect telemetry, analytics, or usage data.
- **No Credential / Auth Modifications:** Prism does not touch Second Life authentication flows, credential handling, or phone home outside standard Second Life grid traffic.
- **Reproducible Checksums:** Official GitHub Releases include a `SHA256SUMS.txt` file so you can verify downloaded installers and portable archives before running them.
