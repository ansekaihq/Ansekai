# Contributing

Thank you for helping with Ansekai.

## Before the first pull request

Every contributor signs the [Contributor License Agreement](CLA.md) once. It keeps your copyright with you and gives the project the right to use your work under the AGPL and under other licenses, so Ansekai can also be offered under a commercial license. Write in the pull request:

> I have read the CLA in CLA.md and I agree to it for this and my future contributions.

A contribution for a company is signed by someone who may sign for it, with the name of the company.

## Code

- C++ follows the Google C++ Style Guide with the names of the project: `PascalCase` types, `snake_case` functions and variables, members with a trailing `_`, `PascalCase` values of an `enum class`. Headers include only what they need, the rest goes in the `.cpp`. Comments are plain English sentences that say why.
- Every change comes with a test, the e2e tests in `backend/tests/e2e` cover behavior a player or a developer sees.
- Commits are `type: what was done`, in the past tense and lower case: `fix: closed sockets with queued operations through the ring`.

## Security

A security problem is reported privately, not in an issue: write to the email in [SECURITY.md](SECURITY.md).
