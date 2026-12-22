# Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org).

## What is signed

The Windows installer published on the [GitHub Releases page](https://github.com/dorayakito/utau-floss/releases), `utau-floss-<version>-windows-x64-setup.exe`.

It is built from this repository's source by GitHub Actions on GitHub-hosted runners (workflow [`.github/workflows/release.yml`](.github/workflows/release.yml)), when a version tag is pushed. Nothing built elsewhere is signed. Every signing request is approved by hand by an approver below.

## Team roles

- Committers and reviewers: [dorayakito](https://github.com/dorayakito)
- Approvers: [dorayakito](https://github.com/dorayakito)

Changes from anyone else arrive as pull requests and are reviewed by a committer before they are merged.

## Privacy policy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it, with one exception that can be turned off:

- **Update check.** When the program starts, it asks GitHub (`api.github.com`) for the list of UTAU FLOSS releases, to tell the user when a newer version exists. The request carries no personal data, no project and no voicebank. GitHub receives the usual data of any web request, such as the IP address ([GitHub's privacy statement](https://docs.github.com/site-policy/privacy-policies/github-general-privacy-statement)). Turn it off in **Settings > Updates** by unchecking "Check for updates when the program starts".

Other connections happen only when the user asks for them:

- Downloading an update the user chose to install, from GitHub.
- Installing an optional feature from the **Features** menu, downloaded from GitHub.
