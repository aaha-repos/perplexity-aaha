// SPDX-License-Identifier: Apache-2.0
#include "policy.h"
#include <QHostAddress>
#include <QRegularExpression>

namespace policy {
namespace {
bool secure(const QUrl &u) {
    return u.isValid() && u.scheme() == "https" && !u.host().isEmpty()
        && !u.authority().contains('@') && u.port(443) == 443;
}
bool service(const QUrl &u) {
    return u.host() == "www.perplexity.ai" || u.host() == "perplexity.ai";
}
bool federated(const QUrl &u) {
    static const QRegularExpression path(
        R"((?:^|/)(?:oauth2?|auth/(?:signin|callback|authorize)/(?:google|apple|sso)|sso)(?:/|$))",
        QRegularExpression::CaseInsensitiveOption);
    return path.match(u.path()).hasMatch();
}
bool asset(const QString &host) {
    return host == "frontend-cdn.perplexity.ai" || host == "pplx-next-static-public.perplexity.ai"
        || host == "edge.perplexity.ai" || host == "r2cdn.perplexity.ai";
}
}

Route navigate(const QUrl &u, bool clicked) {
    if (!secure(u) || federated(u)) return Route::Deny;
    if (service(u)) return Route::Inside;
    const QString h = u.host();
    if (!clicked || h.endsWith('.') || !h.contains('.') || !QHostAddress(h).isNull()
        || h.endsWith(".local") || h.endsWith(".localhost") || h.endsWith(".perplexity.ai")
        || h == "accounts.google.com" || h.endsWith(".accounts.google.com")
        || h == "appleid.apple.com" || h == "login.microsoftonline.com")
        return Route::Deny;
    return Route::AskBrowser;
}

bool download(const QUrl &u) {
    if (u.scheme() == "blob")
        return navigate(QUrl(u.path()), false) == Route::Inside;
    return navigate(u, false) == Route::Inside;
}

bool request(const QUrl &u, Kind kind) {
    if (kind == Kind::Document || kind == Kind::Frame)
        return navigate(u, false) == Route::Inside;
    if (u.scheme() == "data") return true;
    if (u.scheme() == "blob") return download(u);
    return secure(u) && ((service(u) && !federated(u)) || asset(u.host()));
}

QString suggestedName(const QString &name) {
    if (name.isEmpty() || name.startsWith('.') || name != name.trimmed() || name.size() > 180
        || name.contains('/') || name.contains('\\')) return "download";
    for (auto c : name) if (!c.isPrint()) return "download";
    return name;
}
}
