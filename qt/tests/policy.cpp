// SPDX-License-Identifier: Apache-2.0
#include "policy.h"
#include <cstdio>

using namespace policy;

int main() {
    int checked = 0, failed = 0;
    auto check = [&](bool ok, QString label) {
        ++checked;
        if (!ok) { ++failed; fprintf(stderr, "Failed: %s\n", qPrintable(label)); }
    };
    for (const char *raw : {"https://www.perplexity.ai/search/q", "https://perplexity.ai:443/"}) {
        QUrl u(raw);
        check(navigate(u, false) == Route::Inside && request(u, Kind::Document), raw);
    }
    for (const char *raw : {"http://www.perplexity.ai", "https://a@www.perplexity.ai/",
             "https://www.perplexity.ai:444/", "file:///etc/hosts", "data:text/html,x",
             "javascript:alert(1)", "perplexity-app://callback", "mailto:a@example.com",
             "https://accounts.google.com/o/oauth2/auth", "https://accounts.google.com./",
             "https://appleid.apple.com/auth", "https://www.perplexity.ai/api/auth/signin/google",
             "https://www.perplexity.ai/api/auth/signin/%67oogle",
             "https://www.perplexity.ai/api/auth/callback/apple", "https://127.0.0.1/",
             "https://[::1]/", "https://localhost/", "https://intranet.local/"}) {
        QUrl u(raw);
        check(navigate(u, true) == Route::Deny && !request(u, Kind::Document)
              && !request(u, Kind::Frame) && !download(u), raw);
    }
    for (const char *raw : {"https://docs.fedoraproject.org/en-US/",
                            "https://www.perplexity.ai.example.org", "https://example.org/"}) {
        QUrl u(raw);
        check(navigate(u, true) == Route::AskBrowser && navigate(u, false) == Route::Deny
              && !request(u, Kind::Resource) && !download(u), raw);
    }
    for (const char *raw : {"https://accounts.google.com/gsi/client", "https://www.google-analytics.com/",
                            "https://count.perplexity.ai", "https://unknown.perplexity.ai/",
                            "https://frontend-cdn.perplexity.ai.evil.example",
                            "https://www.perplexity.ai/api/auth/signin/google"}) {
        check(!request(QUrl(raw), Kind::Resource), raw);
    }
    const QUrl cdn("https://frontend-cdn.perplexity.ai/font.woff2");
    check(request(cdn, Kind::Resource) && !request(cdn, Kind::Document)
          && !request(cdn, Kind::Frame), "CDN only as resource");
    check(download(QUrl("blob:https://www.perplexity.ai/1234"))
          && !download(QUrl("blob:https://example.org/1234")), "blob ownership");
    check(suggestedName("research notes.pdf") == "research notes.pdf", "display name");
    for (const auto *name : {".hidden", "..", "/tmp/abc", "foo\\bar", "a\nb", "a\u202Efdp.exe", ""})
        check(suggestedName(QString::fromUtf8(name)) == "download", name);
    printf("%d policy checks, %d failures\n", checked, failed);
    return failed ? 1 : 0;
}
