#pragma once

#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantList>

// A long list of rows (QVariantMaps) for a view, handed over as it is: a
// QVariantList is turned into a JavaScript array as it reaches QML, every
// value of every row with it, some 70 ms for 10,000 films on a fast PC and
// several times that on a Raspberry Pi, the menus standing still meanwhile.
// Of this a view reads the rows it draws (at()), or one value of every row
// (column()). The views read it through views/Components/Rows.js, which
// takes an array alike.
class RowList {
    Q_GADGET
    Q_PROPERTY(int length READ length CONSTANT FINAL)

public:
    RowList() = default;
    explicit RowList(const QVariantList &rows) : m_rows(rows) {}
    // The rows as a signal's or a method's QVariant: a RowList to QML, and to
    // C++ one that toList() gives the rows of.
    static QVariant of(const QVariantList &rows);

    int length() const { return int(m_rows.size()); }
    // The row at an index, undefined to QML where there is none.
    Q_INVOKABLE QVariant at(int index) const { return m_rows.value(index); }
    // A key's value of every row, undefined of a row without it.
    Q_INVOKABLE QVariantList column(const QString &key) const;
    // These rows with others ahead of them.
    Q_INVOKABLE QVariant after(const QVariantList &head) const { return of(head + m_rows); }
    Q_INVOKABLE QVariantList all() const { return m_rows; }

private:
    QVariantList m_rows;
};

Q_DECLARE_METATYPE(RowList)
