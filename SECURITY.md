# Security policy

## Reporting a vulnerability

Report it privately, through GitHub's private vulnerability reporting: the **Security** tab of this repository, then
**Report a vulnerability** (https://github.com/kp-community/Kingpin/security/advisories/new). Do not open a public
issue, pull request or discussion for it.

Say which version it affects (a release, or a commit of `main`) and how to reproduce it. A small file, demo or packet
that shows it helps most. We answer on the report and work out the fix and its release with you there.

## Supported versions

The latest release and `main`. Fixes go into `main` and the next release; older releases and release candidates are not
patched.

## What counts as a vulnerability

**Untrusted input** is what the game receives from other people: servers and clients over the network, master servers
and server browsers, files a server makes the client download (maps, models, images, sounds, paks, player model lists),
and demos and other content shared by others.

**Trusted** are the player's own commands, configuration and installed files, the game library the player installed,
and a server's administrator (`rcon` with the right password included). The game library (`gamex86.dll` and the 64-bit
ones) is not part of this repository.

A **vulnerability** is a way for untrusted input to break:

- **confidentiality**: disclose the player's passwords, private settings or memory contents;
- **integrity**: write memory it should not, run commands or change settings that only the player may (local-only
  commands, write-protected settings), write files outside the game's folders, or load code.

A movement module (`qcommon/kpmovecode.h`) runs in a sandbox: a way for one to get out of it, on a server or a client,
is a vulnerability, whoever installed the module.

**Denial of service** (a crash, hang or fatal exit caused by untrusted input) is an ordinary bug: report it as a public
issue. A crash can hide a memory error, though. If it comes from reading or writing outside a buffer or from using
freed memory, or you cannot tell, report it privately: we move it to a public issue if it is only a denial of service.

## Severity

We rate a vulnerability with its CVSS v3.1 base score, as GitHub's security advisories compute it.

## Disclosure

Vulnerabilities are fixed in private and released with a GitHub security advisory, which is published when the release
that contains the fix is out. Reporters are credited in the advisory if they wish.
