// SPDX-License-Identifier: GPL-3.0-or-later

#include <QtTest>
#include <QAbstractItemModelTester>
#include <QJsonArray>
#include <QListWidget>
#include <QPersistentModelIndex>
#include <QSettings>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include "remote/mainwindow.h"
#include "remote/syncstore.h"
#include "remote/transferlistmodel.h"
#include "remote/transferlistproxy.h"
#include "remote/uitememanager.h"
using namespace Qt::Literals::StringLiterals;
using namespace Remote;
namespace {
QString id(int n) { return QString::number(n,16).rightJustified(40,u'0'); }
QJsonObject tasks(int count) {
    QJsonObject data;
    for (int i=0; i<count; ++i)
        data.insert(id(i), QJsonObject{{u"name"_s,u"Task %1"_s.arg(i)}, {u"state"_s,u"downloading"_s},
            {u"dlspeed"_s,i+1}, {u"category"_s,i%2 ? u"Parent/Child"_s : QString()},
            {u"tags"_s,i%2 ? u"one, one, two"_s : QString()}});
    return data;
}
}
class LargeListChecks : public QObject {
    Q_OBJECT
private slots:
    void snapshotsPreservePartialFields() {
        SyncStore store;
        const auto apply = [&](int rid, const QJsonObject &fields, bool full = false) {
            return store.apply({{u"rid"_s, rid}, {u"full_update"_s, full},
                {u"torrents"_s, QJsonObject{{id(0), fields}}}});
        };
        QVERIFY(apply(1, {{u"name"_s, u"First"_s}, {u"unknown"_s, 7}}, true));
        // Equal field counts do not imply a complete snapshot.
        QVERIFY(apply(2, {{u"name"_s, u"Second"_s}, {u"state"_s, u"downloading"_s}}));
        QCOMPARE(store.torrents().value(id(0)).value(u"unknown"_s).toInt(), 7);
        const QJsonObject complete {{u"name"_s, u"Third"_s}, {u"unknown"_s, 8},
            {u"state"_s, u"stoppedDL"_s}, {u"new_field"_s, true}};
        QVERIFY(apply(3, complete));
        QCOMPARE(store.torrents().value(id(0)), complete);
        QVERIFY(apply(4, {{u"name"_s, u"Fourth"_s}}));
        QCOMPARE(store.torrents().value(id(0)).value(u"new_field"_s), QJsonValue(true));
        QCOMPARE(store.torrents().value(id(0)).value(u"unknown"_s).toInt(), 8);
        QVERIFY(apply(5, {{u"name"_s, u"Fresh snapshot"_s}}, true));
        QCOMPARE(store.torrents().value(id(0)), (QJsonObject{{u"name"_s, u"Fresh snapshot"_s}}));
    }

    void stateChangesInvalidateAllColumns() {
        SyncStore store;
        TransferListModel model(&store);
        QVERIFY(store.apply({{u"rid"_s, 1}, {u"full_update"_s, true}, {u"torrents"_s, tasks(1)}}));
        QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
        QVERIFY(store.apply({{u"rid"_s, 2},
            {u"torrents"_s, QJsonObject{{id(0), QJsonObject{{u"state"_s, u"stoppedDL"_s}}}}}}));
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().at(0).value<QModelIndex>().column(), 0);
        QCOMPARE(changes.first().at(1).value<QModelIndex>().column(), TransferListModel::NB_COLUMNS - 1);
    }

    void lastActivityLabelsRefreshWithoutTimestampChanges() {
        qint64 now = 1800000000;
        SyncStore store;
        TransferListModel model(&store, nullptr, [&now] { return now; });
        QJsonObject torrents = tasks(4);
        for (int row : {0, 1, 3}) {
            QJsonObject torrent = torrents.value(id(row)).toObject();
            torrent.insert(u"last_activity"_s, now - ((row == 3) ? 3600 : 59));
            torrents.insert(id(row), torrent);
        }
        QVERIFY(store.apply({{u"rid"_s, 1}, {u"full_update"_s, true}, {u"torrents"_s, torrents}}));
        const auto activityIndex = [&](int row) { return model.indexForID(id(row), TransferListModel::TR_LAST_ACTIVITY); };
        const QString firstLabel = activityIndex(0).data().toString();
        const QString olderLabel = activityIndex(3).data().toString();
        const QString unavailableLabel = activityIndex(2).data().toString();
        auto *timer = model.findChild<QTimer *>(u"lastActivityRefreshTimer"_s);
        QVERIFY(timer && timer->isActive());
        QVERIFY(timer->interval() >= 60000);
        QCOMPARE(timer->thread(), model.thread());
        QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);

        // Normal column-level synchronization must remain narrow.
        QVERIFY(store.apply({{u"rid"_s, 2},
            {u"torrents"_s, QJsonObject{{id(0), QJsonObject{{u"time_active"_s, 100}}}}}}));
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().at(0).value<QModelIndex>().column(), TransferListModel::TR_TIME_ELAPSED);
        QCOMPARE(changes.first().at(1).value<QModelIndex>().column(), TransferListModel::TR_TIME_ELAPSED);
        changes.clear();

        now += 2; // Cross the first minute without sleeping or changing last_activity.
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().at(0).value<QModelIndex>(), activityIndex(0));
        QCOMPARE(changes.first().at(1).value<QModelIndex>(), activityIndex(1));
        const QList<int> expectedRoles {Qt::DisplayRole, Qt::ToolTipRole,
            TransferListModel::UnderlyingDataRole, TransferListModel::AdditionalUnderlyingDataRole};
        QCOMPARE(changes.first().at(2).value<QList<int>>(), expectedRoles);
        QVERIFY(activityIndex(0).data().toString() != firstLabel);
        QCOMPARE(activityIndex(0).data(Qt::ToolTipRole), activityIndex(0).data());
        QCOMPARE(activityIndex(0).data(TransferListModel::UnderlyingDataRole).toLongLong(), 61);
        QCOMPARE(activityIndex(2).data().toString(), unavailableLabel);
        QCOMPARE(activityIndex(3).data().toString(), olderLabel);
        changes.clear();

        now += 20; // The formatted labels are unchanged: do not repaint or re-sort.
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(changes.size(), 0);
        now += 60;
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(changes.size(), 2); // The unavailable middle row splits the ranges.
        QCOMPARE(changes.at(0).at(0).value<QModelIndex>(), activityIndex(0));
        QCOMPARE(changes.at(0).at(1).value<QModelIndex>(), activityIndex(1));
        QCOMPARE(changes.at(1).at(0).value<QModelIndex>(), activityIndex(3));
        QCOMPARE(changes.at(1).at(1).value<QModelIndex>(), activityIndex(3));
        QCOMPARE(changes.at(1).at(2).value<QList<int>>(), expectedRoles);
        changes.clear();

        // A server timestamp update already notifies the cell and refreshes its label cache.
        QVERIFY(store.apply({{u"rid"_s, 3},
            {u"torrents"_s, QJsonObject{{id(0), QJsonObject{{u"last_activity"_s, now - 30}}}}}}));
        changes.clear();
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(changes.size(), 0);
        store.reset();
        changes.clear();
        now += 60;
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(changes.size(), 0);
    }

    void sortingTracksSourceChanges() {
        QStandardItemModel source(3, TransferListModel::NB_COLUMNS);
        const auto put = [&](int row, const QString &name, int speed) {
            source.setData(source.index(row, TransferListModel::TR_NAME), name, TransferListModel::UnderlyingDataRole);
            source.setData(source.index(row, TransferListModel::TR_DLSPEED), speed, TransferListModel::UnderlyingDataRole);
            source.setData(source.index(row, TransferListModel::TR_DLSPEED), 10 - speed, Qt::UserRole + 100);
        };
        put(0, u"Task 10"_s, 1);
        put(1, u"Task 2"_s, 1);
        put(2, u"Task 3"_s, 2);
        TransferListProxy proxy;
        proxy.setSourceModel(&source);
        proxy.sort(TransferListModel::TR_NAME);
        proxy.sort(TransferListModel::TR_DLSPEED);
        const auto nameAt = [&](int row) {
            return proxy.index(row, TransferListModel::TR_NAME).data(TransferListModel::UnderlyingDataRole).toString();
        };
        QCOMPARE(nameAt(0), u"Task 2"_s);
        QCOMPARE(nameAt(1), u"Task 10"_s);
        QPersistentModelIndex retained(proxy.index(0, TransferListModel::TR_NAME));
        QSignalSpy layouts(&proxy, &QAbstractItemModel::layoutChanged);
        source.setData(source.index(0, TransferListModel::TR_RATIO), 3, TransferListModel::UnderlyingDataRole);
        source.setData(source.index(0, TransferListModel::TR_NAME), u"Tooltip"_s, Qt::ToolTipRole);
        QCOMPARE(layouts.size(), 0); // Unrelated columns/roles must keep the narrow update path.
        source.setData(source.index(0, TransferListModel::TR_NAME), u"Task 1"_s, TransferListModel::UnderlyingDataRole);
        QCOMPARE(nameAt(0), u"Task 1"_s);
        QCOMPARE(nameAt(1), u"Task 2"_s);
        QCOMPARE(retained.row(), 1);
        QCOMPARE(retained.data(TransferListModel::UnderlyingDataRole).toString(), u"Task 2"_s);
        source.setData(source.index(0, TransferListModel::TR_NAME), u"Task 10"_s, TransferListModel::UnderlyingDataRole);
        QCOMPARE(nameAt(0), u"Task 2"_s);
        QCOMPARE(retained.row(), 0);
        source.setData(source.index(1, TransferListModel::TR_DLSPEED), 4, TransferListModel::UnderlyingDataRole);
        source.setData(source.index(1, TransferListModel::TR_DLSPEED), 6, Qt::UserRole + 100);
        QCOMPARE(nameAt(2), u"Task 2"_s);
        QCOMPARE(retained.data(TransferListModel::UnderlyingDataRole).toString(), u"Task 2"_s);
        proxy.sort(TransferListModel::TR_DLSPEED, Qt::DescendingOrder);
        QCOMPARE(nameAt(0), u"Task 2"_s);
        proxy.setSortRole(Qt::UserRole + 100);
        QCOMPARE(nameAt(0), u"Task 10"_s);
        proxy.setSortRole(TransferListModel::UnderlyingDataRole);
        QCOMPARE(nameAt(0), u"Task 2"_s);
        source.removeRow(1);
        QCOMPARE(nameAt(0), u"Task 3"_s);
        source.insertRow(0);
        put(0, u"Task 1"_s, 9);
        QCOMPARE(nameAt(0), u"Task 1"_s);
        source.setSortRole(TransferListModel::UnderlyingDataRole);
        source.sort(TransferListModel::TR_NAME);
        QCOMPARE(nameAt(0), u"Task 1"_s);
        QStandardItemModel replacement(1, TransferListModel::NB_COLUMNS);
        replacement.setData(replacement.index(0, TransferListModel::TR_NAME), u"Replacement"_s, TransferListModel::UnderlyingDataRole);
        proxy.setSourceModel(&replacement);
        QCOMPARE(proxy.rowCount(), 1);
        QCOMPARE(nameAt(0), u"Replacement"_s);
        layouts.clear();
        source.setData(source.index(0, TransferListModel::TR_NAME), u"Old source"_s, TransferListModel::UnderlyingDataRole);
        QCOMPARE(layouts.size(), 0);
        source.clear(); // disconnected source must not disturb the replacement
        QCOMPARE(nameAt(0), u"Replacement"_s);
        replacement.clear();
        QCOMPARE(proxy.rowCount(), 0);
        proxy.setSourceModel(nullptr);
        QCOMPARE(proxy.rowCount(), 0);
    }
    void synchronizationClassifiesFilterChanges() {
        SyncStore store;
        TransferListModel model(&store);
        QSignalSpy finished(&model,&TransferListModel::synchronizationFinished);
        QVERIFY(store.apply({{u"rid"_s,1},{u"full_update"_s,true},{u"torrents"_s,tasks(1)}}));
        QCOMPARE(finished.count(),1);
        QVERIFY(finished.takeFirst().at(0).toBool()); // newly added row

        QVERIFY(store.apply({{u"rid"_s,2},{u"torrents"_s,QJsonObject{{id(0),QJsonObject{{u"dlspeed"_s,5000}}}}}}));
        QCOMPARE(finished.count(),1);
        QVERIFY(!finished.takeFirst().at(0).toBool()); // still active; sidebar active count is stable

        QVERIFY(store.apply({{u"rid"_s,3},{u"torrents"_s,QJsonObject{{id(0),QJsonObject{{u"upspeed"_s,100}}}}}}));
        QCOMPARE(finished.count(),1);
        QVERIFY(!finished.takeFirst().at(0).toBool()); // one speed falls while the other remains active

        QVERIFY(store.apply({{u"rid"_s,4},{u"torrents"_s,QJsonObject{{id(0),QJsonObject{{u"dlspeed"_s,0},{u"upspeed"_s,0}}}}}}));
        QCOMPARE(finished.count(),1);
        QVERIFY(finished.takeFirst().at(0).toBool()); // active status changes

        QVERIFY(store.apply({{u"rid"_s,5},{u"torrents"_s,QJsonObject{{id(0),QJsonObject{{u"state"_s,u"pausedDL"_s}}}}}}));
        QCOMPARE(finished.count(),1);
        QVERIFY(finished.takeFirst().at(0).toBool());

        QVERIFY(store.apply({{u"rid"_s,6},{u"torrents"_s,QJsonObject{{id(0),QJsonObject{{u"tags"_s,u"one"_s}}}}}}));
        QCOMPARE(finished.count(),1);
        QVERIFY(finished.takeFirst().at(0).toBool());
    }
    void bulkChangesPreserveSortAndIdentity() {
        SyncStore store;
        TransferListModel model(&store);
        TransferListProxy proxy;
        proxy.setSourceModel(&model);
        proxy.sort(TransferListModel::TR_DLSPEED,Qt::DescendingOrder);
        QVERIFY(store.apply({{u"rid"_s,1},{u"full_update"_s,true},{u"torrents"_s,tasks(4096)}}));
        QCOMPARE(proxy.rowCount(),4096);
        QPersistentModelIndex retained(proxy.mapFromSource(model.indexForID(id(2050))));
        QSignalSpy changes(&model,&QAbstractItemModel::dataChanged);
        QSignalSpy resets(&model,&QAbstractItemModel::modelReset);
        QJsonObject patch;
        for (int i=0;i<4096;++i)
            patch.insert(id(i),QJsonObject{{u"dlspeed"_s,4096-i}});
        QVERIFY(store.apply({{u"rid"_s,2},{u"torrents"_s,patch}}));
        QCOMPARE(changes.count(),1);
        QCOMPARE(changes.constFirst().at(0).value<QModelIndex>().column(),TransferListModel::TR_DLSPEED);
        QCOMPARE(changes.constFirst().at(1).value<QModelIndex>().column(),TransferListModel::TR_DLSPEED);
        QCOMPARE(resets.count(),0);
        QCOMPARE(retained.data(TransferListModel::TorrentIDRole).toString(),id(2050));
        for(int i=0;i<4096;++i)
            QCOMPARE(proxy.index(i,0).data(TransferListModel::TorrentIDRole).toString(),id(i));
        changes.clear();
        QVERIFY(store.apply({{u"rid"_s,3},{u"torrents"_s,patch}}));
        QCOMPARE(changes.count(),0);
        proxy.setCategory(u"Parent"_s);
        proxy.setTag(u"one"_s);
        QCOMPARE(proxy.rowCount(),2048);
        const QJsonObject categoryPatch {{id(1),QJsonObject{{u"category"_s,u"Other"_s}}}};
        QVERIFY(store.apply({{u"rid"_s,4},{u"torrents"_s,categoryPatch}}));
        QCOMPARE(proxy.rowCount(),2047);
        proxy.setCategory(u"Parent"_s);
        proxy.setTag(u"one"_s);
        QCOMPARE(proxy.rowCount(),2047);
        proxy.setTrackerTorrentIDs(QSet<QString>{id(3),id(5)});
        QCOMPARE(proxy.rowCount(),2);
        proxy.setTrackerTorrentIDs(QSet<QString>{id(3),id(5)});
        QCOMPARE(proxy.rowCount(),2);
    }
    void removalRangesKeepModelContract() {
        SyncStore store;
        TransferListModel model(&store);
        QAbstractItemModelTester tester(&model,QAbstractItemModelTester::FailureReportingMode::QtTest);
        QVERIFY(store.apply({{u"rid"_s,1},{u"full_update"_s,true},{u"torrents"_s,tasks(40)}}));
        QPersistentModelIndex kept(model.indexForID(id(25)));
        QSignalSpy removed(&model,&QAbstractItemModel::rowsRemoved);
        QJsonArray ids;
        for(int i=5;i<20;++i) ids.append(id(i));
        ids.append(id(30));
        QVERIFY(store.apply({{u"rid"_s,2},{u"torrents_removed"_s,ids}}));
        QCOMPARE(removed.count(),2);
        QCOMPARE(model.rowCount(),24);
        QCOMPARE(kept.data(TransferListModel::TorrentIDRole).toString(),id(25));
        for(int row=0;row<model.rowCount();++row) {
            auto index=model.index(row,0);
            QCOMPARE(model.indexForID(index.data(TransferListModel::TorrentIDRole).toString(),0),index);
        }
        store.reset();
        QCOMPARE(model.rowCount(),0);
        QVERIFY(!kept.isValid());
    }
    void sidebarCountsAndSelection() {
        QTemporaryDir dir;
        QSettings settings(dir.filePath(u"ui.ini"_s),QSettings::IniFormat);
        Connection connection;
        MainWindow window(&connection,nullptr,&settings);
        auto *store=const_cast<SyncStore *>(connection.store());
        QVERIFY(store->apply({{u"rid"_s,1},{u"full_update"_s,true},{u"torrents"_s,tasks(1000)}}));
        auto *tags=window.findChild<QListWidget *>(u"tagFilter"_s);
        auto *categories=window.findChild<QTreeWidget *>(u"categoryFilter"_s);
        QVERIFY(tags && categories);
        QCOMPARE(tags->count(),4);
        QCOMPARE(tags->item(1)->text(),u"Untagged (500)"_s);
        QCOMPARE(tags->item(2)->text(),u"one (500)"_s);
        QCOMPARE(categories->topLevelItem(2)->text(0),u"Parent (500)"_s);
        auto *parent=categories->topLevelItem(2);
        auto *tag=tags->item(2);
        parent->setExpanded(false);
        tags->setCurrentItem(tag);
        auto index=window.taskProxy()->mapFromSource(window.taskModel()->indexForID(id(3)));
        QVERIFY(index.isValid());
        window.taskView()->selectionModel()->select(index,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        window.taskView()->selectionModel()->setCurrentIndex(index,QItemSelectionModel::NoUpdate);
        QJsonObject patch;
        for(int i=0;i<1000;++i) patch.insert(id(i),QJsonObject{{u"dlspeed"_s,1000-i}});
        QVERIFY(store->apply({{u"rid"_s,2},{u"torrents"_s,patch}}));
        QCOMPARE(tags->item(2),tag);
        QCOMPARE(categories->topLevelItem(2),parent);
        QVERIFY(!parent->isExpanded());
        QCOMPARE(tags->currentItem(),tag);
        QCOMPARE(window.selectedIDs(),QStringList{id(3)});
        QCOMPARE(window.taskView()->currentIndex().data(TransferListModel::TorrentIDRole).toString(),id(3));
        const QJsonObject labelPatch {{id(3),QJsonObject{{u"tags"_s,QString()},{u"category"_s,QString()}}}};
        QVERIFY(store->apply({{u"rid"_s,3},{u"torrents"_s,labelPatch}}));
        QCOMPARE(tag->text(),u"one (499)"_s);
        QCOMPARE(parent->text(0),u"Parent (499)"_s);
        QCOMPARE(parent->child(0)->text(0),u"Child (499)"_s);
        QCOMPARE(tags->item(1)->text(),u"Untagged (501)"_s);
        QCOMPARE(window.taskProxy()->rowCount(),499);
        QVERIFY(store->apply({{u"rid"_s,4},{u"tags"_s,QJsonArray{u"extra"_s}},
            {u"categories"_s,QJsonObject{{u"New/Sub"_s,QJsonObject()}}}}));
        QCOMPARE(tags->count(),5);
        QCOMPARE(tags->currentItem()->data(Qt::UserRole).toString(),u"one"_s);
        bool found=false;
        for(QTreeWidgetItemIterator it(categories);*it;++it)
            found |= (*it)->data(0,Qt::UserRole).toString()==u"New/Sub";
        QVERIFY(found);
    }
    void categoryIndentationFollowsHierarchy() {
        QTemporaryDir dir;
        QSettings settings(dir.filePath(u"ui.ini"_s), QSettings::IniFormat);
        Connection connection;
        MainWindow window(&connection, nullptr, &settings);
        auto *store = const_cast<SyncStore *>(connection.store());
        auto *tree = window.findChild<QTreeWidget *>(u"categoryFilter"_s);
        QVERIFY(tree);
        window.show();
        QVERIFY(store->apply({{u"rid"_s, 1}, {u"full_update"_s, true},
            {u"categories"_s, QJsonObject{{u"Docs"_s, QJsonObject()}}}}));
        QCoreApplication::processEvents();
        QCOMPARE(tree->indentation(), 0);
        QCOMPARE(tree->visualItemRect(tree->topLevelItem(0)).left(), 0);
        QVERIFY(window.grab().save(qEnvironmentVariable("QBITRA_LAYOUT_DIR") + u"/sidebar-flat.png"_s));
        QVERIFY(store->apply({{u"rid"_s, 2},
            {u"categories"_s, QJsonObject{{u"Docs/Child"_s, QJsonObject()}}}}));
        QCoreApplication::processEvents();
        QVERIFY(tree->indentation() > 0);
        auto *parent = tree->topLevelItem(2);
        QVERIFY(parent && parent->childCount() == 1);
        parent->setExpanded(true);
        const int expandedHeight = tree->height();
        const int rowHeight = tree->sizeHintForRow(0);
        QCOMPARE(expandedHeight, 4 * rowHeight + rowHeight / 2);
        parent->setExpanded(false);
        QCOMPARE(tree->height(), expandedHeight - rowHeight);
        QVERIFY(store->apply({{u"rid"_s, 3},
            {u"categories_removed"_s, QJsonArray{u"Docs/Child"_s}}}));
        QCoreApplication::processEvents();
        QCOMPARE(tree->indentation(), 0);
    }
    void iconCacheFollowsTheme() {
        SyncStore store;
        TransferListModel model(&store);
        QVERIFY(store.apply({{u"rid"_s,1},{u"full_update"_s,true},{u"torrents"_s,tasks(1)}}));
        const auto index=model.indexForID(id(0));
        auto *theme=UIThemeManager::instance();
        theme->setColorMode(ThemeColorMode::Light);
        const auto first=index.data(Qt::DecorationRole).value<QIcon>();
        QVERIFY(!first.isNull());
        QCOMPARE(index.data(Qt::DecorationRole).value<QIcon>().cacheKey(),first.cacheKey());
        theme->setTheme(false,{},false);
        theme->setColorMode(ThemeColorMode::Light);
        const auto second=index.data(Qt::DecorationRole).value<QIcon>();
        QVERIFY(second.cacheKey()!=first.cacheKey());
        theme->setColorMode(ThemeColorMode::Dark);
        const auto dark=index.data(Qt::DecorationRole).value<QIcon>();
        QVERIFY(dark.cacheKey()!=second.cacheKey());
        theme->setColorMode(ThemeColorMode::Light);
    }
};
QTEST_MAIN(LargeListChecks)
#include "large_list_checks.moc"
