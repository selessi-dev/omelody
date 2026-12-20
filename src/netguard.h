#pragma once

#include <QByteArray>
#include <QHostAddress>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>

namespace NetGuard {

inline constexpr const char *kUserAgent = "Omelody/1.1.0 (https://github.com/selessi-dev/omelody)";
inline constexpr qint64 kMaxJsonResponseBytes = 2 * 1024 * 1024;
inline constexpr qint64 kMaxArtworkResponseBytes = 20 * 1024 * 1024;
inline constexpr int kMaxRedirects = 3;

inline bool isSafeArtworkUrl(const QUrl &url) {
    if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0)
        return false;
    if (!url.userInfo().isEmpty())
        return false;
    const int port = url.port();
    if (port != -1 && port != 443)
        return false;

    const QString host = url.host().trimmed().toLower();
    if (host.isEmpty() || host == QStringLiteral("localhost") || host.endsWith(QStringLiteral(".local")))
        return false;

    // Reject raw IPv4/IPv6 literals (prevents SSRF to loopback / RFC1918 / link-local).
    QHostAddress addr;
    if (addr.setAddress(host))
        return false;

    static const QStringList kAllowedSuffixes = {
        QStringLiteral(".mzstatic.com"),
        QStringLiteral(".dzcdn.net"),
        QStringLiteral(".deezer.com"),
    };
    for (const QString &suffix : kAllowedSuffixes) {
        if (host.endsWith(suffix) && host.size() > suffix.size())
            return true;
    }
    return false;
}

inline bool isAllowedApiUrl(const QUrl &url, const QStringList &allowedHosts) {
    if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0)
        return false;
    if (!url.userInfo().isEmpty())
        return false;
    const int port = url.port();
    if (port != -1 && port != 443)
        return false;
    const QString host = url.host().trimmed().toLower();
    if (host.isEmpty())
        return false;
    QHostAddress addr;
    if (addr.setAddress(host))
        return false;
    return allowedHosts.contains(host);
}

inline QNetworkRequest prepareRequest(const QUrl &url, int timeoutMs = 9000) {
    QNetworkRequest req(url);
    req.setTransferTimeout(timeoutMs);
    req.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(kUserAgent));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    req.setMaximumRedirectsAllowed(kMaxRedirects);
    return req;
}

inline void enforceRedirectPolicy(QNetworkReply *reply, std::function<bool(const QUrl &)> isAllowed) {
    if (!reply)
        return;
    QObject::connect(reply, &QNetworkReply::redirected, reply, [reply, isAllowed = std::move(isAllowed)](const QUrl &target) {
        if (isAllowed && isAllowed(target))
            emit reply->redirectAllowed();
        else
            reply->abort();
    });
}

// Aborts the reply immediately if Content-Length or streamed bytes exceed maxBytes.
inline void enforceResponseSizeCap(QNetworkReply *reply, qint64 maxBytes) {
    if (!reply || maxBytes <= 0)
        return;

    QObject::connect(reply, &QNetworkReply::metaDataChanged, reply, [reply, maxBytes] {
        bool ok = false;
        const qint64 contentLength = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong(&ok);
        if (ok && contentLength > maxBytes)
            reply->abort();
    });

    QObject::connect(reply, &QNetworkReply::downloadProgress, reply,
                     [reply, maxBytes](qint64 bytesReceived, qint64 bytesTotal) {
                         if (bytesReceived > maxBytes || (bytesTotal > 0 && bytesTotal > maxBytes))
                             reply->abort();
                     });

    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply, maxBytes] {
        if (reply->bytesAvailable() > maxBytes)
            reply->abort();
    });
}

inline QByteArray readBounded(QNetworkReply *reply, qint64 maxBytes, bool *overflow = nullptr) {
    if (overflow)
        *overflow = false;
    if (!reply || maxBytes <= 0)
        return {};
    if (reply->bytesAvailable() > maxBytes) {
        if (overflow)
            *overflow = true;
        return {};
    }
    QByteArray data = reply->read(maxBytes + 1);
    if (data.size() > maxBytes) {
        if (overflow)
            *overflow = true;
        return {};
    }
    return data;
}

} // namespace NetGuard
