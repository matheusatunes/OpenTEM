# Security policy

## Supported versions

| Version | Supported |
|---|---|
| 0.2.x | Yes |
| 0.1.x | No |

Fixes are made on the current release only. Please update to the newest version before you report a problem.

## What counts as a security problem

OpenTEM is a desktop program. It runs locally, has no user accounts or telemetry, and opens a network connection only for the optional search of the Crystallography Open Database (HTTPS). The main risk is opening a damaged or deliberately malformed file. Please report:

- a file (`.emd`, `.dm3`, `.dm4`, `.blo`, `.mib`, ARINA `.h5`, `.cif`, TIFF/PNG, palette or settings JSON) that makes OpenTEM crash, hang, use all the memory, or read or write outside its buffers;
- anything that lets a file or a server answer run code, write files outside the folders the user chose, or start other programs;
- any network connection other than the ones described above.

Wrong scientific results are bugs, not security problems. Report them as normal issues.

## How to report

- **Preferred:** report it privately through GitHub: on the repository page, open **Security → Report a vulnerability**. Only the maintainers can see the report.
- If that is not possible, open a normal issue that only says you have found a security problem. Do not include details or files, and we will contact you.

Please include the OpenTEM version, the operating system, and the steps to reproduce the problem. If the problem needs a file, attach a small one, and send only data you are allowed to share.

## What happens next

We aim to reply within two weeks. We will confirm the problem, fix it in a new release, and credit you in the release notes unless you prefer not to be named. Please give us a reasonable time to publish a fix before you disclose the problem publicly.

## Testing done before release

Before release 0.1.0, the file readers were tested with AddressSanitizer and UndefinedBehaviorSanitizer and with mutation fuzzing (about two million inputs). The problems found were fixed. The Velox and ARINA readers use the HDF5 library, so build OpenTEM against a current HDF5 release.

OpenTEM is provided without warranty. See sections 15–16 of the [licence](LICENSE).
