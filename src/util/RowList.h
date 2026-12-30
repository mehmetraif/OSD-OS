#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <functional>
#include <memory>

// A long list of rows (QVariantMaps) for a view, handed over as it is: a
// QVariantList is turned into a JavaScript array as it reaches QML, every
// value of every row with it, some 70 ms for 10,000 films on a fast PC and
// several times that on a Raspberry Pi, the menus standing still meanwhile.
// Of this a view reads the rows it draws (at()), one value of every row
// (column()), or asks which row it looks for (first(), indexOf(),
// longest()). The views read it through views/Components/Rows.js, which
// takes an array alike.
class RowList {
    Q_GADGET
    Q_PROPERTY(int length READ length CONSTANT FINAL)

public:
    // A row made as it is read, and one value of it.
    using MakeRow = std::function<QVariantMap(int)>;
    using ReadValue = std::function<QVariant(int, const QString &)>;

    RowList() = default;
    explicit RowList(const QVariantList &rows) : m_rows(rows), m_length(int(rows.size())) {}
    // The rows as a signal's or a method's QVariant: a RowList to QML, and to
    // C++ one that toList() gives the rows of.
    static QVariant of(const QVariantList &rows);
    // As many rows made only as they are read, of a list that would take long
    // to make whole. value gives one value of a row without making the row,
    // asked only for the keys named: of any other, no row has one to look for.
    static QVariant made(int length, const MakeRow &row, const QStringList &keys, const ReadValue &value);

    int length() const { return m_length; }
    // The row at an index, undefined to QML where there is none.
    Q_INVOKABLE QVariant at(int index) const;
    // A key's value of every row, undefined of a row without it.
    Q_INVOKABLE QVariantList column(const QString &key) const;
    // The first row with a value for a key other than false, 0 and "", and
    // the first whose value it is; -1 where there is none.
    Q_INVOKABLE int first(const QString &key) const;
    Q_INVOKABLE int indexOf(const QString &key, const QVariant &value) const;
    // The rows with the longest texts for a key, `most` of them.
    Q_INVOKABLE QVariantList longest(const QString &key, int most) const;
    // These rows with others ahead of them.
    Q_INVOKABLE QVariant after(const QVariantList &head) const { return of(head + all()); }
    Q_INVOKABLE QVariantList all() const;

private:
    // Whether a row may have a value for a key, and a row's.
    bool has(const QString &key) const { return !m_made || m_made->keys.contains(key); }
    QVariant valueAt(int index, const QString &key) const;

    struct Made { MakeRow row; QStringList keys; ReadValue value; };
    QVariantList m_rows;
    std::shared_ptr<const Made> m_made;
    int m_length = 0;
};

Q_DECLARE_METATYPE(RowList)
