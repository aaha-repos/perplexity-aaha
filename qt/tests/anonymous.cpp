// SPDX-License-Identifier: Apache-2.0
// Opt-in startup check. Never attaches to a saved profile or submits a query.
#include "policy.h"
#include "shell.h"
#include <QApplication>
#include <QSet>
#include <QTimer>
#include <QWebEngineLoadingInfo>
#include <QWebEngineProfile>
#include <QWebEngineView>
#include <cstdio>

class Audit final : public Filter {
    QSet<QString> seen;
public:
    void interceptRequest(QWebEngineUrlRequestInfo &info) override {
        Filter::interceptRequest(info);
        const auto host = info.requestUrl().host();
        if (host.isEmpty()) return;
        const auto line = (info.changed() ? "blocked " : "allowed ") + host;
        if (!seen.contains(line)) {
            seen.insert(line);
            printf("%s\n", qPrintable(line));
        }
    }
};

int main(int argc, char **argv) {
    if (argc != 1 || qEnvironmentVariableIsSet("QTWEBENGINE_DISABLE_SANDBOX")
        || qEnvironmentVariableIsSet("QTWEBENGINE_CHROMIUM_FLAGS")
        || qEnvironmentVariableIsSet("QTWEBENGINEPROCESS_PATH")
        || qEnvironmentVariableIsSet("QTWEBENGINE_REMOTE_DEBUGGING")) return 2;
    QApplication app(argc, argv);
    Audit audit;
    QWebEngineProfile profile;
    if (!profile.isOffTheRecord()) return 2;
    configureProfile(profile);
    profile.setUrlRequestInterceptor(&audit);
    Shell window(profile);
    window.setWindowTitle("Temporary anonymous startup check");
    window.setEnabled(false);
    window.show();
    auto *page = window.view()->page();
    QObject::connect(page, &QWebEnginePage::loadingChanged, &window, [](const QWebEngineLoadingInfo &info) {
        if (info.status() == QWebEngineLoadingInfo::LoadSucceededStatus)
            printf("Document loaded, code %d\n", info.errorCode());
    });
    QTimer::singleShot(18000, &window, [page, &app] {
        page->toPlainText([&app](const QString &text) {
            const bool ready = text.contains("Sign In", Qt::CaseInsensitive)
                && text.contains("Search", Qt::CaseInsensitive);
            printf("English sign-in and search controls present: %s\n", ready ? "yes" : "unconfirmed");
            app.exit(ready ? 0 : 1);
        });
    });
    QTimer::singleShot(30000, &app, [&app] { app.exit(3); });
    window.view()->load(policy::home);
    return app.exec();
}
