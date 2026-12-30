#include "gzip.h"
#include "inflate.h"

namespace
{
// CRC-32 (IEEE 802.3, polynomial 0xEDB88320, reflected). Table built once.
const quint32 *crcTable()
{
	static quint32 table[256];
	static bool ready = false;
	if (!ready)
	{
		for (int i = 0; i < 256; ++i)
		{
			quint32 c = quint32(i);
			for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
			table[i] = c;
		}
		ready = true;
	}
	return table;
}

quint32 crc32(const QByteArray &data)
{
	const quint32 *table = crcTable();
	quint32 crc = 0xFFFFFFFFu;
	for (const char c : data) crc = table[(crc ^ quint8(c)) & 0xFF] ^ (crc >> 8);
	return crc ^ 0xFFFFFFFFu;
}

void appendLe32(QByteArray &out, quint32 v)
{
	out.append(char(v & 0xFF));
	out.append(char((v >> 8) & 0xFF));
	out.append(char((v >> 16) & 0xFF));
	out.append(char((v >> 24) & 0xFF));
}

bool fail(QString *error, const QString &message)
{
	if (error) *error = message;
	return false;
}
} // namespace

QByteArray gzipCompress(const QByteArray &data, QString *error)
{
	if (error) error->clear();

	QByteArray deflate;
	if (data.isEmpty())
	{
		// qCompress() returns just the size prefix for empty input, so build the
		// empty DEFLATE stream by hand (fixed-Huffman final block with only EOB).
		deflate = QByteArray("\x03\x00", 2);
	}
	else
	{
		// qCompress() -> [4B size BE][2B zlib header][raw DEFLATE][4B adler32]
		const QByteArray z = qCompress(data, 6);
		if (z.size() < 10)
		{
			if (error) *error = QStringLiteral("compression failed");
			return {};
		}
		deflate = z.mid(6, z.size() - 10);
	}

	QByteArray out;
	out.reserve(10 + deflate.size() + 8);
	// Header: ID1 ID2 CM FLG MTIME(4) XFL OS
	out.append(char(0x1F));
	out.append(char(0x8B));
	out.append(char(0x08)); // CM = deflate
	out.append(char(0x00)); // FLG = 0 (no optional fields)
	out.append(char(0x00)); // MTIME = 0 (deterministic)
	out.append(char(0x00));
	out.append(char(0x00));
	out.append(char(0x00));
	out.append(char(0x00)); // XFL
	out.append(char(0xFF)); // OS = 255 (unknown)
	out.append(deflate);
	appendLe32(out, crc32(data));
	appendLe32(out, quint32(data.size()));
	return out;
}

bool gzipDecompress(const QByteArray &data, QByteArray &output, QString *error)
{
	if (error) error->clear();
	output.clear();
	if (data.size() < 18) return fail(error, QStringLiteral("gzip stream too short"));
	if (quint8(data.at(0)) != 0x1F || quint8(data.at(1)) != 0x8B)
	{
		return fail(error, QStringLiteral("not a gzip stream"));
	}
	if (quint8(data.at(2)) != 0x08) return fail(error, QStringLiteral("unsupported gzip compression method"));

	const quint8 flg = quint8(data.at(3));
	int offset = 10;
	if (flg & 0x04) // FEXTRA
	{
		if (offset + 2 > data.size()) return fail(error, QStringLiteral("truncated gzip extra field"));
		const int xlen = quint8(data.at(offset)) | (quint8(data.at(offset + 1)) << 8);
		offset += 2 + xlen;
	}
	auto skipZeroTerminated = [&](const char *what)
	{
		while (offset < data.size() && data.at(offset) != '\0') ++offset;
		if (offset >= data.size()) return fail(error, QString::fromLatin1(what));
		++offset; // skip the null terminator
		return true;
	};
	if (flg & 0x08 && !skipZeroTerminated("truncated gzip name")) return false;    // FNAME
	if (flg & 0x10 && !skipZeroTerminated("truncated gzip comment")) return false; // FCOMMENT
	if (flg & 0x02) offset += 2; // FHCRC
	if (offset >= data.size()) return fail(error, QStringLiteral("truncated gzip header"));

	return inflateRaw(data.mid(offset), output, error);
}
