#include "persistent_file.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <cstring>
#include <algorithm>

namespace persistence {
bool read_file(const QString& path, QByteArray& bytes, QString& error) {
    error.clear();
    bytes.clear();
    QFile file(path);
    if (!file.exists()) return true;
    if (!file.open(QIODevice::ReadOnly)) {
        error = "Cannot read " + path + ": " + file.errorString();
        return false;
    }
    bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        error = "Cannot read " + path + ": " + file.errorString();
        return false;
    }
    return true;
}

namespace {
bool with_file_lock(const QString& path, const std::function<bool()>& operation, QString& error) {
    error.clear();
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        error = "Cannot create storage folder for " + path;
        return false;
    }
    QLockFile lock(path + ".lock");
    if (!lock.tryLock(1000)) {
        error = "Cannot lock " + path + ". Another instance may be saving it.";
        return false;
    }
    return operation();
}
bool commit_file(const QString& path, const QByteArray& bytes, QString& error) {
    QSaveFile output(path);
    // Never fall back to truncating the existing file if atomic replacement
    // fails. A failed save must leave the previous session/preferences intact.
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) {
        error = "Cannot save " + path + ": " + output.errorString();
        return false;
    }
    return true;
}
bool has_contents(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() != bytes.size()) return false;
    // Drawing sidecars can be large. Compare in bounded chunks instead of
    // retaining another complete copy just to detect an unchanged save.
    char buffer[64 * 1024];
    qint64 offset = 0;
    while (offset < bytes.size()) {
        const auto count = file.read(buffer, std::min<qint64>(sizeof(buffer), bytes.size() - offset));
        if (count <= 0 || std::memcmp(buffer, bytes.constData() + offset, size_t(count)) != 0) return false;
        offset += count;
    }
    return file.atEnd();
}
}

bool update_file(const QString& path, const FileEdit& edit, QString& error) {
    return with_file_lock(path, [&] {
        QByteArray bytes;
        if (!read_file(path, bytes, error)) return false;
        const auto previous = bytes;
        if (!edit(bytes, error)) return false;
        return bytes == previous || commit_file(path, bytes, error);
    }, error);
}

bool write_file(const QString& path, const QByteArray& bytes, QString& error) {
    return with_file_lock(path, [&] { return has_contents(path, bytes) || commit_file(path, bytes, error); }, error);
}

bool save_preference(const QString& path, const QString& name, const QString& value, QString& error) {
    static const QRegularExpression valid_name("^[A-Za-z_][A-Za-z_0-9]*$");
    if (!valid_name.match(name).hasMatch() || value.contains('\n') || value.contains('\r')) {
        error = "A local preference must have one setting name and a single-line value.";
        return false;
    }
    return update_file(path, [&](QByteArray& bytes, QString&) {
        const QRegularExpression setting("^\\s*" + QRegularExpression::escape(name) + "(?:\\s|$)");
        auto lines = QString::fromUtf8(bytes).split('\n');
        for (int i = int(lines.size()) - 1; i >= 0; --i)
            if (setting.match(lines[i]).hasMatch()) lines.removeAt(i);
        auto contents = lines.join('\n');
        if (!contents.isEmpty() && !contents.endsWith('\n')) contents += '\n';
        bytes = (contents + name + " " + value + '\n').toUtf8();
        return true;
    }, error);
}
}
