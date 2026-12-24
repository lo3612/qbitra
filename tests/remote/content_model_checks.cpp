// SPDX-License-Identifier: GPL-3.0-or-later

#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QPersistentModelIndex>
#include <QSignalSpy>
#include <QTest>

#include "remote/contentmodel.h"
#include "remote/localization.h"

using namespace Qt::Literals::StringLiterals;
using Remote::ContentModel;

namespace
{
    QJsonObject file(const int index, const QString &path, const double size, const double progress,
        const int priority, const QJsonValue &availability = QJsonValue(QJsonValue::Undefined))
    {
        QJsonObject result {{u"index"_s, index}, {u"name"_s, path}, {u"size"_s, size},
            {u"progress"_s, progress}, {u"priority"_s, priority}};
        if (!availability.isUndefined())
            result.insert(u"availability"_s, availability);
        return result;
    }

    QModelIndex indexForPath(const ContentModel &model, const QString &path, const QModelIndex &parent = {})
    {
        for (int row = 0; row < model.rowCount(parent); ++row)
        {
            const QModelIndex index = model.index(row, ContentModel::COL_NAME, parent);
            if (index.data(ContentModel::PathRole).toString() == path)
                return index;
            const QModelIndex child = indexForPath(model, path, index);
            if (child.isValid())
                return child;
        }
        return {};
    }

    QVariant value(const QModelIndex &index, const int column)
    {
        return index.siblingAtColumn(column).data(ContentModel::UnderlyingDataRole);
    }
}

class ContentModelChecks final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QLocale::setDefault(QLocale::c());
    }

    void nestedIgnoredFiles()
    {
        ContentModel model;
        QJsonArray files {
            file(0, u"root/mixed/deeper/ignored.bin"_s, 90, 0, 0, 99),
            file(1, u"root/mixed/deeper/completed.bin"_s, 10, 1, 1, 2.5),
            file(2, u"root/mixed/partial.bin"_s, 20, 0.5, 6, 0.5),
            file(3, u"root/pending.bin"_s, 80, 0, 1, 1)};
        QVERIFY(model.apply(files, true));

        const QPersistentModelIndex root(indexForPath(model, u"root"_s));
        const QModelIndex mixed = indexForPath(model, u"root/mixed"_s);
        const QModelIndex deeper = indexForPath(model, u"root/mixed/deeper"_s);
        QVERIFY(root.isValid() && mixed.isValid() && deeper.isValid());
        QCOMPARE(value(root, ContentModel::COL_SIZE).toDouble(), 200.0);
        QCOMPARE(value(root, ContentModel::COL_PROGRESS).toDouble(), 20.0 / 110.0 * 100);
        QCOMPARE(value(root, ContentModel::COL_REMAINING).toDouble(), 90.0);
        QCOMPARE(value(root, ContentModel::COL_AVAILABILITY).toDouble(), 115.0 / 110.0);
        QCOMPARE(root.data(Qt::CheckStateRole).toInt(), static_cast<int>(Qt::PartiallyChecked));

        QCOMPARE(value(mixed, ContentModel::COL_SIZE).toDouble(), 120.0);
        QCOMPARE(value(mixed, ContentModel::COL_PROGRESS).toDouble(), 20.0 / 30.0 * 100);
        QCOMPARE(value(mixed, ContentModel::COL_REMAINING).toDouble(), 10.0);
        QCOMPARE(value(mixed, ContentModel::COL_AVAILABILITY).toDouble(), 35.0 / 30.0);
        QCOMPARE(value(deeper, ContentModel::COL_SIZE).toDouble(), 100.0);
        QCOMPARE(value(deeper, ContentModel::COL_PROGRESS).toDouble(), 100.0);
        QCOMPARE(value(deeper, ContentModel::COL_REMAINING).toDouble(), 0.0);
        QCOMPARE(value(deeper, ContentModel::COL_AVAILABILITY).toDouble(), 2.5);

        // Priority changes with unchanged paths must also refresh the aggregates.
        QJsonObject partial = files.at(2).toObject();
        partial.insert(u"priority"_s, 0);
        files.replace(2, partial);
        QVERIFY(model.apply(files, true));
        QVERIFY(root.isValid());
        QCOMPARE(value(root, ContentModel::COL_SIZE).toDouble(), 200.0);
        QCOMPARE(value(root, ContentModel::COL_PROGRESS).toDouble(), 10.0 / 90.0 * 100);
        QCOMPARE(value(root, ContentModel::COL_REMAINING).toDouble(), 80.0);
        QCOMPARE(value(root, ContentModel::COL_AVAILABILITY).toDouble(), 105.0 / 90.0);
    }

    void allIgnoredFiles()
    {
        ContentModel model;
        QVERIFY(model.apply({file(0, u"root/ignored.bin"_s, 90, 0, 0, 2.5),
            file(1, u"root/sub/partial.bin"_s, 10, 0.5, 0)}, true));
        const QModelIndex root = indexForPath(model, u"root"_s);
        const QModelIndex sub = indexForPath(model, u"root/sub"_s);
        QVERIFY(root.isValid() && sub.isValid());
        QCOMPARE(value(root, ContentModel::COL_SIZE).toDouble(), 100.0);
        QCOMPARE(value(root, ContentModel::COL_PROGRESS).toDouble(), 100.0);
        QCOMPARE(value(root, ContentModel::COL_REMAINING).toDouble(), 0.0);
        QVERIFY(!value(root, ContentModel::COL_AVAILABILITY).isValid());
        QCOMPARE(root.data(Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Unchecked));
        QCOMPARE(value(sub, ContentModel::COL_PROGRESS).toDouble(), 100.0);
        QCOMPARE(value(sub, ContentModel::COL_REMAINING).toDouble(), 0.0);
        QCOMPARE(value(model.indexForFile(1), ContentModel::COL_REMAINING).toDouble(), 5.0);
    }

    void availability_data()
    {
        QTest::addColumn<double>("availability");
        QTest::newRow("none") << 0.0;
        QTest::newRow("half-copy") << 0.5;
        QTest::newRow("one-copy") << 1.0;
        QTest::newRow("multiple-copies") << 2.5;
    }

    void availability()
    {
        QFETCH(double, availability);
        ContentModel model;
        QVERIFY(model.apply({file(0, u"root/file.bin"_s, 10, 0.5, 1, availability)}, true));
        const QModelIndex leaf = model.indexForFile(0);
        const QModelIndex root = leaf.parent();
        for (const QModelIndex &index : {leaf, root})
        {
            const QModelIndex cell = index.siblingAtColumn(ContentModel::COL_AVAILABILITY);
            QCOMPARE(cell.data(ContentModel::UnderlyingDataRole).toDouble(), availability);
            QCOMPARE(cell.data().toString(), Remote::numberDateLocale().toString(availability, 'f', 3));
            QVERIFY(!cell.data().toString().contains(u'%'));
            QCOMPARE(value(index, ContentModel::COL_PROGRESS).toDouble(), 50.0);
        }
    }

    void missingAvailability()
    {
        ContentModel model;
        QVERIFY(model.apply({file(0, u"root/file.bin"_s, 10, 0.5, 1),
            file(1, u"root/sub/file.bin"_s, 30, 0.25, 1)}, true));
        const QModelIndex leaf = model.indexForFile(1);
        const QModelIndex sub = leaf.parent();
        const QModelIndex root = sub.parent();
        for (const QModelIndex &index : {leaf, sub, root})
        {
            const QModelIndex cell = index.siblingAtColumn(ContentModel::COL_AVAILABILITY);
            QVERIFY(!cell.data(ContentModel::UnderlyingDataRole).isValid());
            QCOMPARE(cell.data().toString(), u"N/A"_s);
        }
        QCOMPARE(value(root, ContentModel::COL_SIZE).toDouble(), 40.0);
        QCOMPARE(value(root, ContentModel::COL_PROGRESS).toDouble(), 12.5 / 40.0 * 100);
        QCOMPARE(value(root, ContentModel::COL_REMAINING).toDouble(), 27.0);
    }

    void missingProgress()
    {
        ContentModel model;
        QJsonObject unknown = file(0, u"root/sub/file.bin"_s, 10, 0, 1);
        unknown.remove(u"progress"_s);
        QVERIFY(model.apply({unknown}, true));
        const QModelIndex root = indexForPath(model, u"root"_s);
        QCOMPARE(value(root, ContentModel::COL_SIZE).toDouble(), 10.0);
        QVERIFY(!value(root, ContentModel::COL_PROGRESS).isValid());
        QVERIFY(!value(root, ContentModel::COL_REMAINING).isValid());
    }

    void writableFlagsPreserveData()
    {
        ContentModel model;
        QVERIFY(model.apply({file(0, u"root/sub/file.bin"_s, 10, 0.5, 1, 2.5),
            file(1, u"root/ignored.bin"_s, 90, 0, 0, 1)}, true));
        const QList<QModelIndex> rows {indexForPath(model, u"root"_s),
            indexForPath(model, u"root/sub"_s), model.indexForFile(0), model.indexForFile(1)};
        const auto snapshot = [&rows]()
        {
            QList<QVariant> result;
            for (const QModelIndex &index : rows)
            {
                result.append(index.data(Qt::CheckStateRole));
                for (int column = 0; column < ContentModel::NB_COL; ++column)
                {
                    const QModelIndex cell = index.siblingAtColumn(column);
                    result.append(cell.data());
                    result.append(cell.data(ContentModel::UnderlyingDataRole));
                }
            }
            return result;
        };
        const QList<QVariant> original = snapshot();
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        QVERIFY(changed.isValid());
        for (const QModelIndex &index : rows)
        {
            QVERIFY(index.isValid());
            QVERIFY(!model.flags(index).testFlag(Qt::ItemIsUserCheckable));
            QVERIFY(!model.flags(index.siblingAtColumn(ContentModel::COL_PRIO)).testFlag(Qt::ItemIsEditable));
        }
        for (const bool writable : {true, false})
        {
            changed.clear();
            model.setWritable(writable);
            QCOMPARE(snapshot(), original);
            QCOMPARE(changed.size(), rows.size());
            QList<QModelIndex> notified;
            for (const auto &arguments : changed)
            {
                const QModelIndex first = qvariant_cast<QModelIndex>(arguments.at(0));
                const QModelIndex last = qvariant_cast<QModelIndex>(arguments.at(1));
                QCOMPARE(first.column(), ContentModel::COL_NAME);
                QCOMPARE(last, first.siblingAtColumn(ContentModel::NB_COL - 1));
                notified.append(first);
            }
            for (const QModelIndex &index : rows)
            {
                QVERIFY(notified.contains(index));
                QCOMPARE(model.flags(index).testFlag(Qt::ItemIsUserCheckable), writable);
                QCOMPARE(model.flags(index.siblingAtColumn(ContentModel::COL_PRIO)).testFlag(Qt::ItemIsEditable), writable);
            }
        }
    }
};

QTEST_MAIN(ContentModelChecks)
#include "content_model_checks.moc"
