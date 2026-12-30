#include "RowList.h"

#include <QVariantMap>
#include <algorithm>
#include <numeric>
#include <vector>

namespace {
QVariant toVariant(const RowList &list) {
    static const bool converts = QMetaType::registerConverter<RowList, QVariantList>(&RowList::all);
    Q_UNUSED(converts)
    return QVariant::fromValue(list);
}
} // namespace

QVariant RowList::of(const QVariantList &rows) {
    return toVariant(RowList(rows));
}

QVariant RowList::made(int length, const MakeRow &row, const QStringList &keys, const ReadValue &value) {
    RowList list;
    list.m_made = std::make_shared<const Made>(Made{ row, keys, value });
    list.m_length = length;
    return toVariant(list);
}

QVariant RowList::at(int index) const {
    if (index < 0 || index >= m_length)
        return QVariant();
    return m_made ? QVariant(m_made->row(index)) : m_rows.at(index);
}

QVariant RowList::valueAt(int index, const QString &key) const {
    if (m_made)
        return has(key) ? m_made->value(index, key) : QVariant();
    const QVariant &row = m_rows.at(index);
    // The row's map where it lies, not a copy of it.
    return row.typeId() == QMetaType::QVariantMap ? static_cast<const QVariantMap *>(row.constData())->value(key)
                                                  : row.toMap().value(key);
}

QVariantList RowList::column(const QString &key) const {
    QVariantList values;
    values.reserve(m_length);
    for (int i = 0; i < m_length; ++i)
        values.append(valueAt(i, key));
    return values;
}

int RowList::first(const QString &key) const {
    for (int i = 0; has(key) && i < m_length; ++i) {
        const QVariant value = valueAt(i, key);
        // As JavaScript has it: a text not empty, a number not 0, any list.
        if (value.typeId() == QMetaType::QString ? !value.toString().isEmpty()
            : value.canConvert<bool>() ? value.toBool() : value.isValid())
            return i;
    }
    return -1;
}

int RowList::indexOf(const QString &key, const QVariant &value) const {
    for (int i = 0; has(key) && i < m_length; ++i) {
        if (valueAt(i, key) == value)
            return i;
    }
    return -1;
}

QVariantList RowList::longest(const QString &key, int most) const {
    std::vector<qsizetype> lengths(m_length);
    for (int i = 0; i < m_length; ++i)
        lengths[i] = valueAt(i, key).toString().size();
    std::vector<int> rows(m_length);
    std::iota(rows.begin(), rows.end(), 0);
    const int kept = std::clamp(most, 0, m_length);
    std::partial_sort(rows.begin(), rows.begin() + kept, rows.end(),
                      [&lengths](int a, int b) { return lengths[a] > lengths[b]; });
    QVariantList longest;
    for (int i = 0; i < kept; ++i)
        longest.append(at(rows[i]));
    return longest;
}

QVariantList RowList::all() const {
    if (!m_made)
        return m_rows;
    QVariantList rows;
    rows.reserve(m_length);
    for (int i = 0; i < m_length; ++i)
        rows.append(m_made->row(i));
    return rows;
}
