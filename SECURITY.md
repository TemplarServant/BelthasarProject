# Security policy

## Reporting

Report a security problem privately, through GitHub's **Report a vulnerability** button on the repository's
Security tab. Please do not open a public issue for it.

You can expect a first answer within a week.

## What counts

- A release package or a tool that runs or downloads something it should not (for example `tools/fetch_saves.py`
  accepting a file whose SHA-256 does not match `tools/third_party_saves.json`).
- A crafted save, asset container or input file that makes the game or a tool run code.
- Any file in the repository or a release that contains data from the game. The CI's tree check and the release's
  leak scan exist to stop that; if one slipped through, report it here so it can be removed quickly.

## Supported versions

Only the latest preview release and `main` receive fixes.
