#include "inflate.h"

#include <QVector>
#include <cstring>

namespace
{
struct BitReader
{
	const QByteArray &in;
	int pos = 0;
	quint32 bitbuf = 0;
	int bitcnt = 0;
	bool bad = false;

	explicit BitReader(const QByteArray &data) : in(data) {}

	int bits(int n)
	{
		quint32 val = 0;
		for (int i = 0; i < n; ++i)
		{
			if (bitcnt == 0)
			{
				if (pos >= in.size()) { bad = true; return 0; }
				bitbuf = quint8(in.at(pos++));
				bitcnt = 8;
			}
			val |= (bitbuf & 1u) << i;
			bitbuf >>= 1;
			--bitcnt;
		}
		return int(val);
	}

	void align() { bitbuf = 0; bitcnt = 0; }
};

struct Huffman
{
	int count[16]{};
	int symbol[320]{};
};

bool construct(Huffman &h, const QVector<int> &lengths)
{
	std::memset(&h, 0, sizeof(h));
	for (int len : lengths)
	{
		if (len < 0 || len > 15) return false;
		++h.count[len];
	}
	int base[16]{};
	base[1] = 0;
	for (int len = 2; len <= 15; ++len) base[len] = base[len - 1] + h.count[len - 1];
	int next[16]{};
	std::memcpy(next, base, sizeof(next));
	for (int sym = 0; sym < lengths.size(); ++sym)
	{
		const int len = lengths.at(sym);
		if (len == 0) continue;
		if (next[len] >= 320) return false;
		h.symbol[next[len]++] = sym;
	}
	return true;
}

int decode(BitReader &br, const Huffman &h)
{
	if (br.bad) return -1;
	int code = 0, first = 0, index = 0;
	for (int len = 1; len <= 15; ++len)
	{
		code |= br.bits(1);
		if (br.bad) return -1;
		const int count = h.count[len];
		if (code - count < first) return h.symbol[index + (code - first)];
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	return -1;
}

const int lenBase[29] = {
	3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
	67, 83, 99, 115, 131, 163, 195, 227, 258
};
const int lenExtra[29] = {
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
const int distBase[30] = {
	1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513,
	769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
const int distExtra[30] = {
	0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10,
	11, 11, 12, 12, 13, 13
};

bool fail(QLatin1String msg, QString *error)
{
	if (error) *error = msg;
	return false;
}
} // namespace

bool inflateRaw(const QByteArray &input, QByteArray &output, QString *error)
{
	if (error) error->clear();
	output.clear();

	BitReader br(input);
	Huffman fixedLit, fixedDist;
	bool fixedReady = false;
	bool finalBlock = false;

	auto ensureFixed = [&]
	{
		if (fixedReady) return;
		QVector<int> lit(288);
		for (int i = 0; i <= 143; ++i) lit[i] = 8;
		for (int i = 144; i <= 255; ++i) lit[i] = 9;
		for (int i = 256; i <= 279; ++i) lit[i] = 7;
		for (int i = 280; i <= 287; ++i) lit[i] = 8;
		construct(fixedLit, lit);
		construct(fixedDist, QVector<int>(32, 5));
		fixedReady = true;
	};

	while (!finalBlock)
	{
		finalBlock = br.bits(1);
		const int type = br.bits(2);
		if (br.bad) return fail(QLatin1String("truncated deflate stream"), error);

		if (type == 0)
		{
			br.align();
			const int len = br.bits(16);
			const int nlen = br.bits(16);
			if (br.bad) return fail(QLatin1String("truncated stored block"), error);
			if (((len ^ 0xFFFF) & 0xFFFF) != nlen)
			{
				return fail(QLatin1String("invalid stored block length"), error);
			}
			if (br.pos + len > input.size())
			{
				return fail(QLatin1String("truncated stored block data"), error);
			}
			output.append(input.constData() + br.pos, len);
			br.pos += len;
			continue;
		}
		if (type != 1 && type != 2)
		{
			return fail(QLatin1String("invalid deflate block type"), error);
		}

		Huffman lit, dist;
		if (type == 1)
		{
			ensureFixed();
			lit = fixedLit;
			dist = fixedDist;
		}
		else
		{
			const int hlit = br.bits(5) + 257;
			const int hdist = br.bits(5) + 1;
			const int hclen = br.bits(4) + 4;
			if (br.bad || hlit > 286 || hdist > 30)
			{
				return fail(QLatin1String("invalid dynamic block header"), error);
			}
			static const int order[19] = {
				16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
			};
			QVector<int> clen(19, 0);
			for (int i = 0; i < hclen; ++i) clen[order[i]] = br.bits(3);
			if (br.bad) return fail(QLatin1String("truncated code length table"), error);

			Huffman cl;
			if (!construct(cl, clen)) return fail(QLatin1String("invalid code length table"), error);

			QVector<int> lens;
			lens.reserve(hlit + hdist);
			while (lens.size() < hlit + hdist)
			{
				const int sym = decode(br, cl);
				if (sym < 0) return fail(QLatin1String("invalid code length symbol"), error);
				if (sym < 16)
				{
					lens.append(sym);
				}
				else if (sym == 16)
				{
					if (lens.isEmpty()) return fail(QLatin1String("repeat with no previous length"), error);
					const int rep = 3 + br.bits(2);
					const int prev = lens.last();
					for (int i = 0; i < rep; ++i) lens.append(prev);
				}
				else if (sym == 17)
				{
					const int rep = 3 + br.bits(3);
					for (int i = 0; i < rep; ++i) lens.append(0);
				}
				else if (sym == 18)
				{
					const int rep = 11 + br.bits(7);
					for (int i = 0; i < rep; ++i) lens.append(0);
				}
				else
				{
					return fail(QLatin1String("invalid code length symbol"), error);
				}
				if (br.bad) return fail(QLatin1String("truncated dynamic block"), error);
				if (lens.size() > hlit + hdist)
				{
					return fail(QLatin1String("code length overflow"), error);
				}
			}
			QVector<int> litLen = lens.mid(0, hlit);
			QVector<int> distLen = lens.mid(hlit, hdist);
			if (!construct(lit, litLen) || !construct(dist, distLen))
			{
				return fail(QLatin1String("invalid huffman table"), error);
			}
		}

		for (;;)
		{
			const int sym = decode(br, lit);
			if (sym < 0) return fail(QLatin1String("invalid literal/length symbol"), error);
			if (sym < 256)
			{
				output.append(char(sym));
				continue;
			}
			if (sym == 256) break;
			const int li = sym - 257;
			if (li < 0 || li >= 29) return fail(QLatin1String("invalid length symbol"), error);
			const int len = lenBase[li] + br.bits(lenExtra[li]);
			const int ds = decode(br, dist);
			if (ds < 0 || ds >= 30) return fail(QLatin1String("invalid distance symbol"), error);
			const int distance = distBase[ds] + br.bits(distExtra[ds]);
			if (br.bad) return fail(QLatin1String("truncated deflate stream"), error);
			if (distance <= 0 || distance > output.size())
			{
				return fail(QLatin1String("invalid back-reference distance"), error);
			}
			for (int i = 0; i < len; ++i)
			{
				output.append(output.at(output.size() - distance));
			}
		}
	}
	return true;
}

bool inflateZlib(const QByteArray &input, QByteArray &output, QString *error)
{
	if (error) error->clear();
	if (input.size() < 2) return fail(QLatin1String("zlib stream too short"), error);
	const quint8 cmf = quint8(input.at(0));
	const quint8 flg = quint8(input.at(1));
	if ((cmf & 0x0F) != 8) return fail(QLatin1String("not a zlib/deflate stream"), error);
	if ((((cmf << 8) | flg) % 31) != 0) return fail(QLatin1String("invalid zlib header"), error);
	if (flg & 0x20) return fail(QLatin1String("zlib preset dictionary unsupported"), error);
	return inflateRaw(input.mid(2), output, error);
}
