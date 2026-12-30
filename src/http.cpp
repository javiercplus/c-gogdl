#include "http.h"

#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

#include <array>

namespace
{
QNetworkRequest makeRequest(const QUrl &url, const QMap<QString, QString> &headers, int timeoutMs)
{
	QNetworkRequest req(url);
	req.setTransferTimeout(timeoutMs);
	req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
	if (!headers.contains("User-Agent")) req.setRawHeader("User-Agent", "c-gogdl/0.1");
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

using SendFn = QNetworkReply *(*)(QNetworkAccessManager &, const QNetworkRequest &, const QByteArray &);

QNetworkReply *sendGet(QNetworkAccessManager &nam, const QNetworkRequest &req, const QByteArray &)
{
	return nam.get(req);
}
QNetworkReply *sendPost(QNetworkAccessManager &nam, const QNetworkRequest &req, const QByteArray &body)
{
	return nam.post(req, body);
}
QNetworkReply *sendPut(QNetworkAccessManager &nam, const QNetworkRequest &req, const QByteArray &body)
{
	return nam.put(req, body);
}
QNetworkReply *sendDelete(QNetworkAccessManager &nam, const QNetworkRequest &req, const QByteArray &)
{
	return nam.deleteResource(req);
}

// Table-driven dispatch: HttpMethod -> send function.
const std::array<SendFn, 4> &sendTable()
{
	static const std::array<SendFn, 4> table{sendGet, sendPost, sendPut, sendDelete};
	return table;
}
} // namespace

HttpResponse httpRequest(HttpMethod method, const QUrl &url, const QMap<QString, QString> &headers,
	const QByteArray &body, int timeoutMs)
{
	QNetworkAccessManager nam;
	const QNetworkRequest req = makeRequest(url, headers, timeoutMs);
	const SendFn send = sendTable()[size_t(method)];
	QNetworkReply *reply = send(nam, req, body);
	QEventLoop loop;
	QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
	loop.exec();
	// reply is a child of nam and is destroyed with it
	return readReply(reply);
}

HttpResponse httpGet(const QUrl &url, const QMap<QString, QString> &headers, int timeoutMs)
{
	return httpRequest(HttpMethod::Get, url, headers, {}, timeoutMs);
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
