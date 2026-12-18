#include "archive.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>
#include <QtZlib/zlib.h>

namespace tempoaxis {
namespace {
constexpr int maxPackage = 256 * 1024 * 1024;
constexpr int maxXml = 128 * 1024 * 1024;
quint16 u16(const char *p) { return qFromLittleEndian<quint16>(p); }
quint32 u32(const char *p) { return qFromLittleEndian<quint32>(p); }
}

// Only read the master file in memory. Do not extract thumbnails, parts,
// attachments or paths named by the archive.
bool masterXml(const QByteArray &data, QByteArray &xml, QString &why)
{
    auto fail = [&](const QString &msg) { why = msg; return false; };
    const auto broken = QStringLiteral("MSCZ 压缩包损坏，或不是有效的 MuseScore 文件。");
    const char *p = data.constData();
    const int size = data.size();
    if (size < 22 || size > maxPackage) return fail(broken);
    int eocd = size - 22;
    for (; eocd >= qMax(0, size - 65557); --eocd) {
        if (u32(p+eocd) == 0x06054b50 && eocd + 22 + u16(p+eocd+20) == size) break;
    }
    if (eocd < qMax(0, size - 65557)) return fail(broken);
    const auto *end = p + eocd;
    if (u32(end+4) || u16(end+8) != u16(end+10) || u16(end+10) == 65535)
        return fail(QStringLiteral("请用 MuseScore 另存为单个常规 MSCZ 文件。"));
    const int entries = u16(end+10);
    quint64 cursor = u32(end+16);
    const quint64 last = cursor + u32(end+12);
    if (last > quint64(eocd)) return fail(broken);
    const char *entry = nullptr;
    QByteArray name;
    for (int i = 0; i < entries; ++i) {
        if (cursor + 46 > last) return fail(broken);
        const char *c = p + cursor;
        if (u32(c) != 0x02014b50) return fail(broken);
        const int len = u16(c+28);
        cursor += 46 + len + u16(c+30) + u16(c+32);
        if (cursor > last) return fail(broken);
        const auto path = QByteArray::fromRawData(c+46, len);
        if (!path.toLower().endsWith(".mscx") || path.contains('/') || path.contains('\\')) continue;
        if (entry) return fail(QStringLiteral("压缩包根目录有多个总谱，请在 MuseScore 中重新保存。"));
        entry = c;
        name = path;
    }
    if (!entry) return fail(QStringLiteral("未找到总谱 MSCX，无法用分谱代替。"));
    const quint64 offset = u32(entry+42);
    const quint32 packed = u32(entry+20), raw = u32(entry+24);
    if (!raw || raw > maxXml || packed > maxPackage)
        return fail(QStringLiteral("总谱为空或超过 128 MiB。"));
    if (offset + 30 > u32(end+16) || u32(p+offset) != 0x04034b50) return fail(broken);
    const auto local = p+offset;
    const int method = u16(entry+10);
    if ((u16(entry+8) | u16(local+6)) & 1 || (method != 0 && method != 8))
        return fail(QStringLiteral("不支持加密或特殊压缩方式，请在 MuseScore 中另存。"));
    const quint64 start = offset + 30 + u16(local+26) + u16(local+28);
    if (start + packed > u32(end+16) || u16(local+8) != method ||
        name != QByteArray::fromRawData(local+30, u16(local+26))) return fail(broken);

    QByteArray out;
    if (method == 0) {
        if (packed != raw) return fail(broken);
        out = QByteArray(p+start, int(raw));
    } else {
        out.resize(int(raw));
        z_stream z{};
        z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(p+start));
        z.avail_in = packed;
        z.next_out = reinterpret_cast<Bytef *>(out.data());
        z.avail_out = raw;
        if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return fail(broken);
        const int result = inflate(&z, Z_FINISH);
        inflateEnd(&z);
        if (result != Z_STREAM_END || z.total_out != raw || z.total_in != packed) return fail(broken);
    }
    if (crc32(0, reinterpret_cast<const Bytef *>(out.constData()), raw) != u32(entry+16))
        return fail(QStringLiteral("总谱的 CRC 校验失败，请重新导出。"));
    xml.swap(out);
    why.clear();
    return true;
}

LoadedScore loadScore(const QString &path)
{
    LoadedScore r;
    r.path = QFileInfo(path).absoluteFilePath();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        r.error = QStringLiteral("无法读取乐谱，请重新导入。");
        return r;
    }
    if (f.size() > maxPackage) {
        r.error = QStringLiteral("乐谱文件超过 256 MiB。");
        return r;
    }
    const auto data = f.read(maxPackage + 1);
    QByteArray xml;
    if (path.endsWith(".mscx", Qt::CaseInsensitive)) {
        if (data.size() > maxXml) { r.error = QStringLiteral("总谱超过 128 MiB。"); return r; }
        xml = data;
    } else if (!masterXml(data, xml, r.error)) return r;
    r.sha256 = QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
    if (!parseScore(xml, r.score, r.error) && r.error.isEmpty()) r.error = QStringLiteral("无法识别总谱。");
    return r;
}
} // namespace tempoaxis
