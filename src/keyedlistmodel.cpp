#include "keyedlistmodel.h"

#include <QSet>

KeyedListModel::KeyedListModel(QObject *parent) : QAbstractListModel(parent) {}

int KeyedListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant KeyedListModel::data(const QModelIndex &index, int role) const
{
    if (role != ModelDataRole || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    return QVariant::fromValue(m_rows[index.row()].value);
}

QHash<int, QByteArray> KeyedListModel::roleNames() const
{
    return {{ModelDataRole, "modelData"}};
}

QJSValue KeyedListModel::get(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows[row].value : QJSValue();
}

void KeyedListModel::setKeyProperty(const QString &key)
{
    const QStringList path = key.isEmpty() ? QStringList() : key.split('.');
    if (path == m_keyPath)
        return;
    m_keyPath = path;
    emit keyPropertyChanged();
    if (!m_values.isUndefined())
        setValues(m_values);
}

QString KeyedListModel::keyOf(const QJSValue &value) const
{
    QJSValue v = value;
    for (const QString &part : m_keyPath)
        v = v.property(part);
    return v.toString();
}

void KeyedListModel::setValues(const QJSValue &values)
{
    m_values = values;
    QVector<Row> next;
    // A JS array, or a list from C++ (a QVariantList property reads as a
    // sequence, which isn't an Array but has a length and indexes).
    const QJSValue lengthValue = values.isObject() ? values.property("length") : QJSValue();
    if (values.isArray() || lengthValue.isNumber()) {
        const int length = lengthValue.toInt();
        next.reserve(length);
        for (int i = 0; i < length; ++i) {
            const QJSValue v = values.property(quint32(i));
            next.append({keyOf(v), v, v.toVariant(QJSValue::ConvertJSObjects)});
        }
    }
    apply(std::move(next));
}

void KeyedListModel::apply(QVector<Row> next)
{
    m_inserted = m_removed = m_updated = 0;
    const int before = int(m_rows.size());
    QSet<QString> nextKeys;
    nextKeys.reserve(next.size());
    for (const Row &row : next)
        nextKeys.insert(row.key);
    if (nextKeys.size() != next.size()) {
        // Duplicate keys can't be matched row to row: start over.
        beginResetModel();
        m_removed = int(m_rows.size());
        m_inserted = int(next.size());
        m_rows = std::move(next);
        endResetModel();
    } else {
        // Rows that went, in contiguous runs from the end.
        for (int i = int(m_rows.size()) - 1; i >= 0;) {
            if (nextKeys.contains(m_rows[i].key)) {
                --i;
                continue;
            }
            int first = i;
            while (first > 0 && !nextKeys.contains(m_rows[first - 1].key))
                --first;
            beginRemoveRows({}, first, i);
            m_rows.remove(first, i - first + 1);
            endRemoveRows();
            m_removed += i - first + 1;
            i = first - 1;
        }
        QSet<QString> present;
        for (const Row &row : m_rows)
            present.insert(row.key);
        // Walk the new order: matching rows stay (updated if changed), rows
        // further down move up, new keys insert.
        for (int i = 0; i < next.size(); ++i) {
            if (i < m_rows.size() && m_rows[i].key == next[i].key) {
                if (m_rows[i].variant != next[i].variant) {
                    m_rows[i] = next[i];
                    ++m_updated;
                    emit dataChanged(index(i), index(i), {ModelDataRole});
                }
                continue;
            }
            if (present.contains(next[i].key)) {
                int from = i + 1;
                while (from < m_rows.size() && m_rows[from].key != next[i].key)
                    ++from;
                beginMoveRows({}, from, from, {}, i);
                m_rows.move(from, i);
                endMoveRows();
                if (m_rows[i].variant != next[i].variant) {
                    m_rows[i] = next[i];
                    ++m_updated;
                    emit dataChanged(index(i), index(i), {ModelDataRole});
                }
                continue;
            }
            int last = i;
            while (last + 1 < next.size() && !present.contains(next[last + 1].key))
                ++last;
            beginInsertRows({}, i, last);
            for (int k = i; k <= last; ++k)
                m_rows.insert(k, next[k]);
            endInsertRows();
            m_inserted += last - i + 1;
            i = last;
        }
    }
    if (m_rows.size() != before)
        emit countChanged();
    emit valuesChanged();
}
