#include "xdelta.h"

#include <array>
#include <cstring>

namespace
{
// Instruction types in the default code table.
enum { NOOP = 0, ADD = 1, RUN = 2, CPY = 3 };

const int kNearModes = 4;
const int kSameModes = 3;
const int kSameStart = 2 + kNearModes; // first "same" address mode
const int kSameCacheSize = kSameModes * 256;

struct Entry
{
	quint8 type1, size1, type2, size2;
};

// Builds the default RFC 3284 code table (256 entries) from the same
// description xdelta3 uses. The result is deterministic and matches xdelta3.
std::array<Entry, 256> buildCodeTable()
{
	std::array<Entry, 256> tbl{};
	const int addSizes = 17;
	const int cpySizes = 15;
	const int cpyModes = 2 + kNearModes + kSameModes; // 9
	const int addCopyAddMax = 4, addCopyNearCpyMax = 6, addCopySameCpyMax = 4;
	const int copyAddAddMax = 1, copyAddNearCpyMax = 4, copyAddSameCpyMax = 4;

	int d = 0;
	tbl[d++] = {RUN, 0, NOOP, 0};
	tbl[d++] = {ADD, 0, NOOP, 0};
	for (int s = 1; s <= addSizes; ++s) tbl[d++] = {ADD, quint8(s), NOOP, 0};

	for (int mode = 0; mode < cpyModes; ++mode)
	{
		tbl[d++] = {quint8(CPY + mode), 0, NOOP, 0};
		for (int s = 4; s < 4 + cpySizes; ++s) tbl[d++] = {quint8(CPY + mode), quint8(s), NOOP, 0};
	}

	for (int mode = 0; mode < cpyModes; ++mode)
	{
		for (int s1 = 1; s1 <= addCopyAddMax; ++s1)
		{
			const int max = (mode < kSameStart) ? addCopyNearCpyMax : addCopySameCpyMax;
			for (int s2 = 4; s2 <= max; ++s2)
				tbl[d++] = {ADD, quint8(s1), quint8(CPY + mode), quint8(s2)};
		}
	}

	for (int mode = 0; mode < cpyModes; ++mode)
	{
		const int max = (mode < kSameStart) ? copyAddNearCpyMax : copyAddSameCpyMax;
		for (int s1 = 4; s1 <= max; ++s1)
			for (int s2 = 1; s2 <= copyAddAddMax; ++s2)
				tbl[d++] = {quint8(CPY + mode), quint8(s1), ADD, quint8(s2)};
	}

	return tbl;
}

// Bounds-checked reader over a byte range.
struct Reader
{
	const char *p;
	const char *end;

	explicit Reader(const QByteArray &data) : p(data.constData()), end(data.constData() + data.size()) {}
	Reader(const char *begin, qsizetype size) : p(begin), end(begin + size) {}

	bool readByte(quint8 &out)
	{
		if (p >= end) return false;
		out = quint8(*p++);
		return true;
	}
	bool readBytes(qsizetype n, const char *&out)
	{
		if (end - p < n) return false;
		out = p;
		p += n;
		return true;
	}
	// VCDIFF integer: big-endian 7-bit groups, high bit = continuation.
	bool readVarint(quint64 &out)
	{
		quint64 v = 0;
		for (;;)
		{
			if (p >= end) return false;
			const quint8 b = quint8(*p++);
			if (v > (quint64(-1) >> 7)) return false; // would overflow
			v = (v << 7) | (b & 0x7F);
			if (!(b & 0x80)) break;
		}
		out = v;
		return true;
	}
};

bool fail(QString *error, const char *message)
{
	if (error) *error = QString::fromLatin1(message);
	return false;
}
} // namespace

bool applyVcdiffPatch(const QByteArray &source, const QByteArray &patch,
	QByteArray &target, QString *error)
{
	if (error) error->clear();
	target.clear();

	const auto codeTable = buildCodeTable();
	Reader r(patch);

	// Header: magic + hdr_indicator.
	quint8 m1 = 0, m2 = 0, m3 = 0, m4 = 0, hdrInd = 0;
	if (!r.readByte(m1) || !r.readByte(m2) || !r.readByte(m3) || !r.readByte(m4))
	{
		return fail(error, "VCDIFF header too short");
	}
	if (m1 != 0xD6 || m2 != 0xC3 || m3 != 0xC4 || m4 != 0x00)
	{
		return fail(error, "not a VCDIFF (xdelta3) stream");
	}
	if (!r.readByte(hdrInd)) return fail(error, "VCDIFF header too short");

	if (hdrInd & 0x04) // VCD_APPHEADER
	{
		quint64 len = 0;
		const char *ignored = nullptr;
		if (!r.readVarint(len) || !r.readBytes(qsizetype(len), ignored))
		{
			return fail(error, "invalid VCDIFF application header");
		}
	}
	if (hdrInd & 0x01) // VCD_SECONDARY
	{
		quint8 secondary = 0;
		if (!r.readByte(secondary)) return fail(error, "invalid VCDIFF secondary indicator");
		if (secondary != 0) return fail(error, "VCDIFF secondary compression is unsupported");
	}
	if (hdrInd & 0x02) // VCD_CODETABLE
	{
		return fail(error, "VCDIFF custom code tables are unsupported");
	}

	quint64 near[kNearModes] = {0, 0, 0, 0};
	int nextSlot = 0;
	quint64 same[kSameCacheSize];
	std::memset(same, 0, sizeof(same));

	while (r.p < r.end)
	{
		quint8 winInd = 0;
		if (!r.readByte(winInd)) return fail(error, "truncated VCDIFF window indicator");
		if (winInd & 0xF8) return fail(error, "unrecognized VCDIFF window indicator bits");

		quint64 cpylen = 0, cpyoff = 0;
		if (winInd & 0x03) // VCD_SOURCE or VCD_TARGET
		{
			if (!r.readVarint(cpylen) || !r.readVarint(cpyoff))
				return fail(error, "invalid VCDIFF copy window");
		}

		quint64 enclen = 0, tgtlen = 0;
		if (!r.readVarint(enclen) || !r.readVarint(tgtlen))
			return fail(error, "invalid VCDIFF window lengths");

		quint8 delInd = 0;
		if (!r.readByte(delInd)) return fail(error, "invalid VCDIFF delta indicator");
		if (delInd != 0) return fail(error, "VCDIFF secondary delta indicator is unsupported");

		quint64 dataLen = 0, instLen = 0, addrLen = 0;
		if (!r.readVarint(dataLen) || !r.readVarint(instLen) || !r.readVarint(addrLen))
			return fail(error, "invalid VCDIFF section lengths");

		if (winInd & 0x04) // VCD_ADLER32 checksum (skipped, not verified)
		{
			for (int i = 0; i < 4; ++i)
			{
				quint8 c = 0;
				if (!r.readByte(c)) return fail(error, "truncated VCDIFF checksum");
			}
		}

		const char *data = nullptr, *inst = nullptr, *addr = nullptr;
		if (!r.readBytes(qsizetype(dataLen), data) || !r.readBytes(qsizetype(instLen), inst)
			|| !r.readBytes(qsizetype(addrLen), addr))
		{
			return fail(error, "truncated VCDIFF window sections");
		}

		Reader dataR(data, dataLen);
		Reader instR(inst, instLen);
		Reader addrR(addr, addrLen);

		quint64 decPos = cpylen; // current output position in the unified address space

		// Decode a single half-instruction; returns false on invalid input.
		auto decodeHalf = [&](quint8 type, quint8 size) -> bool
		{
			if (type == NOOP) return true;

			quint64 sz = size;
			if (sz == 0 && !instR.readVarint(sz)) return false;

			if (type >= CPY)
			{
				const int mode = type - CPY;
				quint64 address = 0;
				if (mode < kSameStart)
				{
					quint64 v = 0;
					if (!addrR.readVarint(v)) return false;
					if (mode == 0) address = v;                    // VCD_SELF
					else if (mode == 1) address = decPos - v;      // VCD_HERE
					else address = v + near[mode - 2];             // VCD_NEAR
				}
				else
				{
					quint8 b = 0;
					if (!addrR.readByte(b)) return false;
					address = same[(mode - kSameStart) * 256 + b]; // VCD_SAME
				}

				near[nextSlot] = address;
				nextSlot = (nextSlot + 1) % kNearModes;
				same[address % kSameCacheSize] = address;

				if (address < cpylen)
				{
					const quint64 soff = cpyoff + address;
					if (soff + sz > quint64(source.size())) return false;
					target.append(source.constData() + qsizetype(soff), qsizetype(sz));
				}
				else
				{
					// Copy from the target window (may overlap; copy byte-by-byte).
					const quint64 toff = address - cpylen;
					for (quint64 i = 0; i < sz; ++i)
					{
						const quint64 idx = toff + i;
						if (idx >= quint64(target.size())) return false;
						target.append(target.at(qsizetype(idx)));
					}
				}
			}
			else if (type == ADD)
			{
				const char *d = nullptr;
				if (!dataR.readBytes(qsizetype(sz), d)) return false;
				target.append(d, qsizetype(sz));
			}
			else if (type == RUN)
			{
				quint8 b = 0;
				if (!dataR.readByte(b)) return false;
				target.append(qsizetype(sz), char(b));
			}
			else
			{
				return false;
			}

			decPos += sz;
			return true;
		};

		while (instR.p < instR.end)
		{
			quint8 code = 0;
			if (!instR.readByte(code)) return fail(error, "truncated VCDIFF instructions");
			const Entry &e = codeTable[code];
			if (!decodeHalf(e.type1, e.size1)) return fail(error, "invalid VCDIFF instruction");
			if (!decodeHalf(e.type2, e.size2)) return fail(error, "invalid VCDIFF instruction");
		}
	}

	return true;
}
