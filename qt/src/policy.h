// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <QUrl>

namespace policy {
inline const QUrl home("https://www.perplexity.ai/");
enum class Route { Inside, AskBrowser, Deny };
enum class Kind { Document, Frame, Resource };
Route navigate(const QUrl &url, bool clicked);
bool request(const QUrl &url, Kind kind);
bool download(const QUrl &url);
QString suggestedName(const QString &name);
}
