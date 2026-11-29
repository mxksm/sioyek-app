#pragma once

#include <QByteArray>
#include <QString>
#include <functional>

namespace persistence {
// A missing file is an empty initial store; unreadable files are errors.
bool read_file(const QString& path, QByteArray& bytes, QString& error);

// Lock the whole read/modify/write transaction, then atomically replace the file.
// Returning false from edit leaves the previous file untouched. Identical bytes
// are not rewritten (important for preference watchers and periodic autosaves).
using FileEdit = std::function<bool(QByteArray& bytes, QString& error)>;
bool update_file(const QString& path, const FileEdit& edit, QString& error);
bool write_file(const QString& path, const QByteArray& bytes, QString& error);
bool save_preference(const QString& path, const QString& name, const QString& value, QString& error);
}
