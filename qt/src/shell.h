// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <QMainWindow>
#include <QPointer>
#include <QWebEngineUrlRequestInterceptor>

class QWebEngineProfile;
class QWebEngineView;
class QWebEngineDownloadRequest;
class QTabWidget;
class Engineering;

void configureProfile(QWebEngineProfile &profile);

class Filter : public QWebEngineUrlRequestInterceptor {
public:
    void interceptRequest(QWebEngineUrlRequestInfo &info) override;
};

class Shell final : public QMainWindow {
public:
    explicit Shell(QWebEngineProfile &profile);
    QWebEngineView *view() const { return web; }
#ifndef PREVIEW_SEARCH_ONLY
    void openEngineering();
#endif

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void securePage(QWebEngineView *target);
    void save(QWebEngineDownloadRequest *request);
    void confirmLink(const QUrl &url);
    QWebEngineView *web;
#ifndef PREVIEW_SEARCH_ONLY
    QWebEngineView *balance;
    QTabWidget *tabs;
    Engineering *engineering;
#endif
    QPointer<QWebEngineDownloadRequest> activeDownload;
    bool choosingFile = false;
    bool asking = false;
};
