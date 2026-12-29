<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# Fedora KDE preview

AAHA Search Preview is an independent Qt client for Perplexity. These are evaluation builds for Fedora 45 x86_64 on KDE Plasma Wayland. They keep separate data from the existing Electron app. The RPM and Flatpak share a desktop ID, so evaluate one launcher at a time.

| Package | Includes | Update path |
| --- | --- | --- |
| `perplexity-aaha-qt-preview` RPM | Hosted Search and the native Computer workspace. Computer uses the separately retrieved official Linux CLI in rootless Podman. | The proposed path is a signed COPR repository after approval. A local RPM alone does not enable updates. |
| `io.github.aaha_repos.PerplexityPreview` Flatpak | Hosted Search only. Network, Wayland and graphics access, with file selection through desktop portals. No host command execution or Podman access. | The evaluation bundle is a single download. A managed remote has not been established. |

For eligible Engineering tasks use **Computer** in the RPM’s native toolbar. A Computer control inside the website uses web billing. Review the [workspace guide](../qt/README.md) before submitting prompts and attachments. Email sign-in was tested in an earlier private Search build. Embedded Google sign-in is unsupported. No vendor code, website assets, private profiles, credentials or account data are packaged.

## Rebuild from reviewed sources

Run from a clean checkout of the exact reviewed commit. Keep outputs outside this tree. The commands below do not install the app or publish packages.

### RPM and COPR

The [spec](../qt/packaging/perplexity-aaha-qt-preview.spec) builds against Fedora Qt. To check the same SRPM path used by COPR, run the following as a regular Fedora 45 user with the [Fedora build dependencies](../.github/workflows/qt-preview.yml) available.

```bash
packaging/check-fedora.sh
work=$(mktemp -d)
make -f .copr/Makefile srpm outdir="$work" spec=qt/packaging/perplexity-aaha-qt-preview.spec
rpmbuild --define "_topdir $work/rebuild" --rebuild "$work"/*.src.rpm
```

The check extracts the SRPM, compares the source and spec, runs the RPM tests and checks the second Qt configuration with the native helper omitted. For a pinned rootless Podman build and disposable DNF installation, upgrade, downgrade and removal checks, use `qt/packaging/build-preview.sh "$work/fedora"`. Dependency provisioning needs network access. The RPM build and lifecycle containers have networking disabled. See [the builder definition](../qt/packaging/Containerfile).

The [manual GitHub check](../.github/workflows/qt-preview.yml) is for a maintainer-reviewed SHA matching the selected ref. It has read-only repository access, runs checks in pinned Fedora userspace and has no publishing step. It does not substitute for a physical desktop test or build a Flatpak bundle.

### COPR configuration for maintainers

Use [COPR's SCM method](https://docs.copr.fedorainfracloud.org/user_documentation.html#how-can-i-build-a-package-from-scm) with these settings once the source is approved for public builds.

| Field | Setting |
| --- | --- |
| Intended project | `aaha-acsf/perplexity-aaha` |
| Chroot | `fedora-45-x86_64` |
| Git URL | `https://github.com/aaha-repos/perplexity-aaha.git` |
| Committish | Full SHA of the independently reviewed, protected revision |
| Subdirectory | Leave empty to build from the repository root |
| Source method | `make srpm` using [the COPR Makefile](../.copr/Makefile) |
| Spec | `qt/packaging/perplexity-aaha-qt-preview.spec` |
| Build settings | No external repositories, build networking or automatic rebuilds. Enable manual repository creation for staging. |

[Manual repository creation](https://docs.copr.fedorainfracloud.org/user_documentation.html#creating-repositories-manually) controls indexing. Build inputs and results can still be public. Verify the project owner, source, build ID, signing key fingerprint through a separate trusted channel, package signature and installed payload before enabling a repository. Keep signature checking on. Test clean installation, upgrades, data preservation, removal and rollback with the signed packages before publishing installation instructions.

### Flatpak

Install the KDE 6.12 SDK and Platform in the build environment from a trusted Flatpak remote. Use Flatpak, flatpak-builder, OSTree, desktop-file-utils and AppStream. The build script stages only the required sources for [the manifest](flatpak/io.github.aaha_repos.PerplexityPreview.yml) and checks the exported bundle.

```bash
work=$(mktemp -d)
packaging/flatpak/build.sh "$work/web"
(cd "$work/web" && sha256sum -c SHA256SUMS)
```

The manifest expects the source tree staged by the script. Use a disposable profile for acceptance testing. Check portal file pickers, downloads, sign-in and persistence on a KDE workstation. Keep the Qt WebEngine sandbox enabled.

## Release status

The candidate packages are unsigned. SHA-256 identifies the tested bytes but does not authenticate a publisher. Distribution requires contributor certification, independent review of the protected revision, maintainer rights and security review, channel approval and verification of the signed installed artifacts. The legacy AppImage release is unchanged.

Original code, tests and packaging are Apache-2.0. This guide and the Bloom illustration are CC BY 4.0, credited to Adam And His Agents (AAHA), 2026. AppStream metadata is CC0-1.0. See [notices](../qt/NOTICE), [license files](../qt) and [Flatpak runtime information](flatpak/NOTICE.flatpak).
