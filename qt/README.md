<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# AAHA Search Preview

Independent Fedora 45 x86_64 KDE Wayland preview. The RPM includes Computer and Search. The Flatpak provides hosted Search only. It omits the native CLI workspace and uses web billing. The Computer controls, shortcuts and usage panel described below apply to the RPM. This Qt 6 Widgets and WebEngine build leaves the Electron client in place. See NOTICE for artwork credits and licensing.

## Computer

This preview opens on **Computer** (Ctrl+1). You can prepare a draft and choose local attachments before signing in. Select **Sign in**, then **Continue in browser**. Match the code and intended account at www.perplexity.ai. Decline any request to connect a device. The official [Linux CLI](https://github.com/perplexityai/perplexity) polls for [account-only approval](https://www.perplexity.ai/help-center/en/articles/2026121104-sign-in-to-the-perplexity-cli). The native Qt composer retains the draft and enables Send on success. Approval never sends it. Never paste a credential, URL or code into this app.

* **Choose a model or preset.** Light is the default and the fallback when the account catalog is unavailable. For a model that offers multiple reasoning levels, choose its effort before sending. A selection is fixed for the chat. More effort can increase cost. The service determines availability and limits.
* **Research.** Type a question or pick a starting point to edit. Only **Send** or Ctrl+Enter submits it. Ask for current primary sources. The transcript styles headings, emphasis, lists, quotes and code. HTML, images and arbitrary Markdown links stay inert. When a new answer supplies an unambiguous numbered source, click its reference or open **Sources & files**. Check the destination before opening it in the system browser. Restored sources are grouped in the panel. When the CLI omits structured sources, the helper looks for explicit numbered HTTPS links next to citation markers. Only matching numbers in a group are clickable. It never assigns a source based on link order. Plain links without a number remain inert. For very large answers, the app limits on-screen formatting and display. Copy and export retain the full text.
* **Activity.** When the CLI reports tool activity, expand the row below the answer to see individual steps. Labels are generated locally from the tool categories. The app omits tool inputs, commands and raw outputs from this list.
* **Files.** Use **+** or drop up to 10 regular files with unique, visible names, up to 50 MiB each and 200 MiB total. Symlinks and folders are unsupported. Activate a listed attachment with Enter or a double-click to remove it before sending. Selected files are uploaded with the next message. **Sources & files** lets you save supported generated files individually under new names, up to 200 MiB each. Service limits can be lower. No automatic download or opening. **Export** writes the conversation and available source URLs as text or Markdown. Review generated content before using it. **Copy answer** puts the latest reply on the system clipboard.
* **Conversation and projects.** Incognito starts outside any project. Perplexity [deletes the session after a day](https://www.perplexity.ai/help-center/en/articles/2026121108-perplexity-cli-privacy-and-incognito-sessions). It is unavailable in History. Select **Saved** before the first message to retain a conversation in the cloud. Choose an existing project or **New project** in Projects. Selecting a project switches to Saved. Project creation takes effect immediately in the account. Check the project and its sharing settings before sending. **New task** (Ctrl+N) resets the model, project and privacy settings. **History** (Ctrl+K) lists this preview’s saved conversations for the signed-in account. Choose **Open task** to retrieve a transcript, sources and files and send a follow-up. Archived, removed, changed or oversized sessions may be unavailable.
* **Credits.** The sidebar and its refresh button show the weekly allowance, regular credits and session receipt when available from the CLI. These can show zero even when there is an Engineering bonus. **Usage & credits** opens a dedicated view of [Usage and credits](https://www.perplexity.ai/account/usage), where the actual Engineering allowance is under Free usage. Website sign-in is separate. The Search page stays in place. An arrow beside the usage button opens the same page in the system browser. Check that the account matches. [Eligible CLI tasks](https://www.perplexity.ai/en-GB/hub/solutions/engineering#pricing) use the bonus first. After expiry or exhaustion the plan or other credits may apply. No local estimate, bonus-only spending cap, purchase or billing control is included.

Toggle the sidebar with Ctrl+B. **Artifacts** displays the current task’s output and references. **Customize** lets you set the conversation text size and whether to open results and expand activity automatically. These preferences are stored in layout.ini in the preview’s XDG config directory. The app follows the light or dark desktop palette at launch. Keyboard focus remains available for the controls, including citations in the sources panel.

**Sign out** clears the displayed conversation, requests account-only logout and disposes of the temporary container. Quitting also attempts cleanup. Sign in again after a restart. The system browser and Search profile remain independent. The helper declines interactive approvals and connector sign-ins. Some requests need another client. An interruption can leave a task running and consuming credits. Check the existing task before sending another message. There is no automatic retry.

### What leaves this computer

The helper sends submitted prompts and chosen files through the CLI to [Perplexity Cloud](https://github.com/perplexityai/perplexity/blob/main/docs/harness/cloud-vs-device.md). Existing account connectors may be available in the cloud. Keep secrets out of prompts and uploads. The helper does not mount a workstation folder, connect the local device, request a GPU or share account access with web scripts. Perplexity processes tasks online, including incognito tasks.

Saved conversation references stay in the XDG data directory under perplexity-aaha-qt-preview/Engineering, in an owner-only file per hashed account identity. The index contains task and project IDs, model, effort and UTC date. Titles, prompts, answers and credentials are excluded. The first line of a new saved request can identify that conversation in memory until sign-out. After restart, history can show a timestamp and abbreviated reference until the task is opened. Clearing these references with the app closed removes local access through History. The cloud records, project data, exports, downloads and clipboard are separate. Sign-out and uninstall leave them in place. No encryption claim is made.

Engineering requires Fedora Python 3, curl and rootless Podman. Podman is a recommended dependency so Search can still work without it. On first use, curl downloads the approximately 101 MB Linux x86_64 archive from releases.perplexity.ai. The helper checks the exact signed-manifest archive hash and the pinned executable hash. The pins come from an earlier verification of the vendor HTTPS installer, its public key, signed installer and signed manifest. Revalidate signatures and the complete chain before changing pins. A version change may require an updated app.

The binary runs inside a digest-pinned Fedora 45 container as a non-root user with a read-only root, dropped capabilities, no new privileges and no container logs. Podman may download that image. The container has network access. Its only application bind mount is the verified, read-only executable. The session home is temporary memory-backed storage. The verified CLI archive persists under the XDG cache root in perplexity-aaha-qt-preview/engineering. No sign-in material belongs in that cache. The archive can be removed with the app closed. Podman manages its separate image cache. No CLI or image is bundled, installed system-wide, or fetched during the build.

## Search

Choose **Search** (Ctrl+2) for the hosted website. The website can display its own Computer button. Tasks sent through that button use web billing. Choose **Computer** in the desktop toolbar (Ctrl+1) to use the official CLI through Qt. Ctrl+Shift+U opens usage separately.

The web client has no access to the CLI session or the native prompt. To quote part of a result, select text on the Search page and click **Add to Computer** in the native toolbar. This appends a plain-text quote for review. Selection alone does nothing. Read any quoted instructions before sending. The app does not transfer the web session, retrieve private page content in the background or submit the draft automatically.

The provider operates the website and determines which features require sign-in. Press F1 for sign-in limits and F6 to switch between the page and toolbar. Use Alt+Left, Alt+Right, Alt+Home, F5 or Ctrl+R for navigation. Ctrl+plus, Ctrl+minus and Ctrl+0 control zoom. Ctrl+Q exits. Confirm external HTTPS citations before opening them in the default browser. Save downloads under a new name. Files selected in the picker or dropped on the site may be uploaded immediately. Folders are unsupported.

Embedded Google and other federated sign-ins are unsupported in Search. Email sign-in worked in the earlier owner-assisted private test. If email only opens a link in a separate browser, stop. Never transfer links, credentials, tokens, cookies or profiles to this app. Website activity can use plan allowances. No provider binary, API key or browser extension is included.

## Data and controls

The Search profile lives under the XDG data directory in perplexity-aaha-qt-preview/Browser. Use a fresh private XDG data, config and cache root for evaluation. A lock prevents concurrent writes. Cache is in memory. Persistent cookies and site storage may survive restart. No encryption claim is made. This preview never imports the Electron profile. Package removal leaves user data and downloaded files in place.

The site and its scripts receive input and may contact the allowed destinations. The application has no AAHA telemetry, script injection, JavaScript bridge, custom callback protocol or automatic updater. The network policy in src/policy.cpp allows HTTPS documents only on www.perplexity.ai and perplexity.ai and four exact additional asset hosts for resources. It also handles local data and first-party blobs. WebSockets, other external hosts, mixed content and custom protocols are unsupported. The strict list may affect site functionality. This filter covers intercepted WebEngine requests only. It is not a system firewall. File picker and download dialogs are explicit user choices. Web permissions are denied. Use Fedora's maintained Qt libraries and keep certificate checking and sandboxing enabled.

## Local checks

Run from the repository root on a reviewed working tree. Use a new temporary build directory. CTest uses an offline fake helper and checks the command and sign-in boundaries without an account. The interactive web fixture uses a synthetic page in a disposable home, with network requests blocked and a local handler for external links.

```bash
build=$(mktemp -d)
cmake -S qt -B "$build" -G Ninja -DPREVIEW_INTERACTIVE_TESTS=ON
cmake --build "$build"
ctest --test-dir "$build" --output-on-failure
"$build/wayland-test"
QT_SCALE_FACTOR=1.5 "$build/wayland-test"
qt/packaging/build-preview.sh "$build/packages"
```

The separate anonymous-test executable makes a real anonymous page load when explicitly launched. It uses an off-the-record profile, disables user input, reports hostnames and startup status, and never submits a query. Do not use it with a signed-in session.

The rootless Podman build pins official Fedora userspace. Only builder preparation needs a package repository. It records the actual working snapshot, builder, RPM payload and dependencies and checks installation, simulated same-source upgrade and downgrade, removal and preservation of synthetic profile markers offline. Check SHA256SUMS inside the output directory. Checksums do not establish publisher authenticity.

## Release hold

Keep artifacts private and unsigned. No managed repository or system installation is configured. Resolve provider terms, rights, sign-in and live workflows before deciding on migration. Require DCO 1.1 certification, independent review, protected source, access and reporting checks, separate signing and publication approval, and physical installed-package validation including signed DNF updates and rollback. Keep the legacy app until a managed channel works.
