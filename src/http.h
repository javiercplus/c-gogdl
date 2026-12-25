#pragma once
#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>
#include <QUrl>
#include <functional>

struct HttpResponse
{
	int status = 0;
	QByteArray body;
	QMap<QString, QString> headers;
	QString error;

	bool ok() const { return error.isEmpty() && status >= 200 && status < 300; }
};

HttpResponse httpGet(const QUrl &url, const QMap<QString, QString> &headers = {},
	int timeoutMs = 30000);

QList<HttpResponse> httpGetBatch(const QList<QUrl> &urls, const QMap<QString, QString> &headers,
	int concurrency, int timeoutMs, std::function<void(int, int)> progress = {});
