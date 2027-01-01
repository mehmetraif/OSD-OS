#pragma once
#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

// A stand-in for a file server, one file on it at every address: the whole of
// it, or what comes after the bytes there already where it is asked for that
// (Range, If-Range), after a redirect to another address as GitHub's releases
// have it. Made to break off halfway, to know no ranges, or to answer them
// wrong, as servers do.
class RangeServer : public QTcpServer {
public:
    enum class Ranges {
        Known,       // the rest where If-Range names the file it has, else the whole
        Unknown,     // the whole, whatever is asked
        Careless,    // the rest whatever If-Range says, as GitHub's servers
        Refused,     // 416
    };
    QByteArray body;
    QByteArray etag = "\"first\"";
    int status = 200;              // another than 200 for every request: a server's error
    Ranges ranges = Ranges::Known;
    qint64 breaksOff = -1;         // the connection closed after this much of an answer's body
    bool stalls = false;           // or left open there, with nothing more sent
    QList<QByteArray> asked;       // each request's Range past the redirect, "" for the whole

    RangeServer() {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                if (!socket->peek(16384).contains("\r\n\r\n"))
                    return;
                const QByteArray request = socket->readAll();
                answer(socket, request);
                if (!stalls || !request.split(' ').value(1).startsWith("/store/"))
                    socket->disconnectFromHost();
            });
        });
    }
    QUrl url(const QString &path) const {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(serverPort()).arg(path));
    }

private:
    static QByteArray header(const QByteArray &request, const QByteArray &name) {
        for (const QByteArray &line : request.split('\n')) {
            if (line.toLower().startsWith(name.toLower() + ':'))
                return line.mid(name.size() + 1).trimmed();
        }
        return QByteArray();
    }
    void answer(QTcpSocket *socket, const QByteArray &request) {
        const QByteArray path = request.split(' ').value(1);
        if (!path.startsWith("/store/")) {
            socket->write("HTTP/1.1 302 Found\r\nLocation: /store" + path + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            return;
        }
        const QByteArray range = header(request, "Range");
        asked << range;
        if (status != 200) {
            socket->write("HTTP/1.1 " + QByteArray::number(status) + " Stand-in\r\nContent-Length: 4\r\nConnection: close\r\n\r\nnone");
            return;
        }
        qint64 from = range.startsWith("bytes=") && range.endsWith('-') ? range.mid(6, range.size() - 7).toLongLong() : 0;
        if (from > 0 && (ranges == Ranges::Refused || from >= body.size())) {
            socket->write("HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */" + QByteArray::number(body.size())
                          + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            return;
        }
        if (ranges == Ranges::Unknown || (ranges == Ranges::Known && header(request, "If-Range") != etag))
            from = 0;
        const QByteArray sent = body.mid(from);
        socket->write((from > 0 ? "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + QByteArray::number(from) + '-'
                                      + QByteArray::number(body.size() - 1) + '/' + QByteArray::number(body.size()) + "\r\n"
                                : QByteArray("HTTP/1.1 200 OK\r\n"))
                      + "ETag: " + etag + "\r\nContent-Length: " + QByteArray::number(sent.size())
                      + "\r\nConnection: close\r\n\r\n" + (breaksOff >= 0 ? sent.left(breaksOff) : sent));
    }
};
