// SPDX-License-Identifier: Apache-2.0
#include "shell.h"
#ifdef PREVIEW_SEARCH_ONLY
#include "policy.h"
#include <QWebEngineView>
#endif
#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QLockFile>
#include <QStandardPaths>
#include <QWebEngineProfileBuilder>

#include <cstdio>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv) {
    // This is not a general browser or URI handler. No unreviewed Chromium flags.
    if (argc != 1 || !qgetenv("QTWEBENGINE_DISABLE_SANDBOX").isEmpty()
        || !qgetenv("QTWEBENGINE_CHROMIUM_FLAGS").isEmpty()
        || !qgetenv("QTWEBENGINE_REMOTE_DEBUGGING").isEmpty()
        || !qgetenv("QTWEBENGINEPROCESS_PATH").isEmpty()) {
        fputs("Unsupported arguments or Qt WebEngine overrides.\n", stderr);
        return 2;
    }
    umask(0077);
    QApplication app(argc, argv);
    app.setApplicationName("perplexity-aaha-qt-preview");
    app.setApplicationDisplayName("AAHA Search Preview");
    app.setDesktopFileName(PREVIEW_ID);
    app.setApplicationVersion(PREVIEW_VERSION);
    app.setWindowIcon(QIcon(":/" PREVIEW_ID ".svg"));

    const auto data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const auto storage = data + "/Browser";
    for (const auto &path : {data, storage}) {
        QFileInfo dir(path);
        if (path.isEmpty() || dir.isSymLink() || !QDir().mkpath(path)) return 3;
        dir.refresh();
        if (!dir.isDir() || dir.ownerId() != geteuid()
            || (dir.permissions() & (QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup
                                   | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther))) {
            fputs("A private preview directory is required.\n", stderr);
            return 3;
        }
    }
    QLockFile lock(data + "/preview.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        fputs("The preview profile is already in use or unavailable.\n", stderr);
        return 4;
    }
    Filter filter;
    using Profile = QWebEngineProfile;
    std::unique_ptr<Profile> profile(QWebEngineProfileBuilder()
        .setPersistentStoragePath(storage)
        .setHttpCacheType(Profile::MemoryHttpCache)
        .setPersistentCookiesPolicy(Profile::OnlyPersistentCookies)
        .setPersistentPermissionsPolicy(Profile::PersistentPermissionsPolicy::AskEveryTime)
        .createProfile("SearchPreview"));
    if (!profile) return 5;
    configureProfile(*profile);
    profile->setUrlRequestInterceptor(&filter);
    Shell window(*profile);
#ifdef PREVIEW_SEARCH_ONLY
    window.view()->load(policy::home);
#else
    window.openEngineering();
#endif
    window.show();
    return app.exec();
}
