#include "RowList.h"

QVariant RowList::of(const QVariantList &rows) {
    static const bool converts = QMetaType::registerConverter<RowList, QVariantList>(&RowList::all);
    Q_UNUSED(converts)
    return QVariant::fromValue(RowList(rows));
}

QVariantList RowList::column(const QString &key) const {
    QVariantList values;
    values.reserve(m_rows.size());
    for (const QVariant &row : m_rows) {
        // The row's map where it lies, not a copy of it.
        values.append(row.typeId() == QMetaType::QVariantMap
                          ? static_cast<const QVariantMap *>(row.constData())->value(key)
                          : row.toMap().value(key));
    }
    return values;
}
