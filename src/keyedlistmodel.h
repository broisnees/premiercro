#pragma once

#include <QAbstractListModel>
#include <QJSValue>
#include <QStringList>
#include <QVector>

// A list model for a Repeater or ListView fed from a JS array. A plain
// array as a model destroys and recreates every delegate whenever the array
// is rebuilt; setting `values` here diffs the new array against the rows by
// key instead, so only rows that came or went create or destroy delegates,
// and a row whose contents changed updates its modelData in place.
//
//   KeyedListModel { id: rows; keyProperty: "item.path"; values: bin.rows }
//   Repeater { model: rows; delegate: Item { required property var modelData } }
//
// keyProperty is a property path into each element ("index", "item.path");
// empty keys the element itself (strings and numbers).
class KeyedListModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QJSValue values READ values WRITE setValues NOTIFY valuesChanged)
    Q_PROPERTY(QString keyProperty READ keyProperty WRITE setKeyProperty NOTIFY keyPropertyChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // Rows created, removed and updated by the last change, for tests.
    Q_PROPERTY(int lastInserted READ lastInserted NOTIFY valuesChanged)
    Q_PROPERTY(int lastRemoved READ lastRemoved NOTIFY valuesChanged)
    Q_PROPERTY(int lastUpdated READ lastUpdated NOTIFY valuesChanged)

public:
    enum Role { ModelDataRole = Qt::UserRole + 1 };
    explicit KeyedListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QJSValue values() const { return m_values; }
    void setValues(const QJSValue &values);
    QString keyProperty() const { return m_keyPath.join('.'); }
    void setKeyProperty(const QString &key);
    int count() const { return int(m_rows.size()); }
    int lastInserted() const { return m_inserted; }
    int lastRemoved() const { return m_removed; }
    int lastUpdated() const { return m_updated; }
    Q_INVOKABLE QJSValue get(int row) const;

    // The diff on plain values, for C++ callers and tests.
    struct Row {
        QString key;
        QJSValue value;
        QVariant variant; // what the row holds, compared to tell a change
    };
    void apply(QVector<Row> next);

signals:
    void valuesChanged();
    void keyPropertyChanged();
    void countChanged();

private:
    QString keyOf(const QJSValue &value) const;

    QJSValue m_values;
    QStringList m_keyPath;
    QVector<Row> m_rows;
    int m_inserted = 0;
    int m_removed = 0;
    int m_updated = 0;
};
