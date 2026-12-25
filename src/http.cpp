#include "http.h"

#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

namespace
{
QNetworkRequest makeRequest(const QUrl &url, const QMap<QString, QString> &headers, int timeoutMs)
{
	QNetworkRequest req(url);
	req.setTransferTimeout(timeoutMs);
	req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
	req.setRawHeader("User-Agent", "c-gogdl/0.1");
	for (auto i = headers.begin(); i != headers.end(); ++i)
	{
		req.setRawHeader(i.key().toLatin1(), i.value().toUtf8());
	}
	return req;
}

HttpResponse readReply(QNetworkReply *reply)
{
	HttpResponse out;
	out.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
	out.body = reply->readAll();
	for (const QByteArray &name : reply->rawHeaderList())
	{
		out.headers.insert(QString::fromLatin1(name).toLower(), QString::fromLatin1(reply->rawHeader(name)));
	}
	if (reply->error() != QNetworkReply::NoError && out.status == 0)
	{
		out.error = reply->errorString();
	}
	return out;
}
} // namespace

HttpResponse httpGet(const QUrl &url, const QMap<QString, QString> &headers, int timeoutMs)
{
	QNetworkAccessManager nam;
	QNetworkReply *reply = nam.get(makeRequest(url, headers, timeoutMs));
	QEventLoop loop;
	QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
	loop.exec();
	// reply is a child of nam and is destroyed with it
	return readReply(reply);
}

QList<HttpResponse> httpGetBatch(const QList<QUrl> &urls, const QMap<QString, QString> &headers,
	int concurrency, int timeoutMs, std::function<void(int, int)> progress)
{
	QList<HttpResponse> out(urls.size());
	if (urls.isEmpty()) return out;
	if (concurrency < 1) concurrency = 1;

	QNetworkAccessManager nam;
	QEventLoop loop;
	int next = 0, active = 0, done = 0;
	const int total = urls.size();

	std::function<void()> pump = [&]
	{
		while (active < concurrency && next < total)
		{
			const int index = next++;
			QNetworkReply *reply = nam.get(makeRequest(urls.at(index), headers, timeoutMs));
			++active;
			QObject::connect(reply, &QNetworkReply::finished, &loop, [&, reply, index]
			{
				out[index] = readReply(reply);
				reply->deleteLater();
				--active;
				++done;
				if (progress) progress(done, total);
				if (done == total) loop.quit();
				pump();
			});
		}
	};

	pump();
	if (done < total) loop.exec();
	return out;
}
