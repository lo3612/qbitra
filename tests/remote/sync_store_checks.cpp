// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QJsonArray>
#include <QSignalSpy>
#include <QTest>

#include "remote/syncstore.h"

using namespace Qt::Literals::StringLiterals;
using Remote::SyncStore;

namespace
{
    QJsonObject snapshot()
    {
        return {{u"rid"_s, 1}, {u"full_update"_s, true},
            {u"torrents"_s, QJsonObject {{u"a"_s, QJsonObject {{u"name"_s, u"Original"_s}}}}},
            {u"server_state"_s, QJsonObject {{u"dl_info_speed"_s, 10}}},
            {u"trackers"_s, QJsonObject {{u"https://tracker.test/announce"_s, QJsonArray {u"a"_s}}}},
            {u"categories"_s, QJsonObject {{u"Docs"_s, QJsonObject {{u"savePath"_s, u"/srv/docs"_s}}}}},
            {u"tags"_s, QJsonArray {u"first"_s}}};
    }
}

class SyncStoreChecks final : public QObject
{
    Q_OBJECT

private slots:
    void malformedCollectionsAreAtomic_data()
    {
        QTest::addColumn<QJsonObject>("invalidFields");
        const QList<QJsonValue> nonArrays {QJsonValue(QJsonValue::Null), false, 42,
            u"invalid"_s, QJsonObject()};
        const QList<QJsonValue> nonObjects {QJsonValue(QJsonValue::Null), false, 42,
            u"invalid"_s, QJsonArray()};
        const QList<QJsonValue> nonStrings {QJsonValue(QJsonValue::Null), false, 42,
            QJsonArray(), QJsonObject()};
        const auto add = [](const QString &name, const QString &field, const QJsonValue &value)
        {
            QTest::newRow(qPrintable(name)) << QJsonObject {{field, value}};
        };
        for (const QString &field : {u"torrents_removed"_s, u"trackers_removed"_s,
            u"categories_removed"_s, u"tags"_s, u"tags_removed"_s})
        {
            for (qsizetype i = 0; i < nonArrays.size(); ++i)
                add(field + u"-type-%1"_s.arg(i), field, nonArrays.at(i));
            for (qsizetype i = 0; i < nonStrings.size(); ++i)
                add(field + u"-element-%1"_s.arg(i), field, QJsonArray {u"valid"_s, nonStrings.at(i)});
        }
        for (const QString &field : {u"torrents"_s, u"server_state"_s, u"trackers"_s})
        {
            for (qsizetype i = 0; i < nonObjects.size(); ++i)
                add(field + u"-type-%1"_s.arg(i), field, nonObjects.at(i));
        }
        for (const QString &field : {u"torrents"_s, u"categories"_s})
        {
            for (qsizetype i = 0; i < nonObjects.size(); ++i)
                add(field + u"-element-%1"_s.arg(i), field,
                    QJsonObject {{u"valid"_s, QJsonObject()}, {u"invalid"_s, nonObjects.at(i)}});
        }
        for (qsizetype i = 0; i < nonArrays.size(); ++i)
            add(u"tracker-hashes-type-%1"_s.arg(i), u"trackers"_s,
                QJsonObject {{u"https://tracker.test/announce"_s, nonArrays.at(i)}});
        for (qsizetype i = 0; i < nonStrings.size(); ++i)
        {
            add(u"tracker-hash-element-%1"_s.arg(i), u"trackers"_s,
                QJsonObject {{u"https://tracker.test/announce"_s, QJsonArray {u"a"_s, nonStrings.at(i)}}});
            add(u"legacy-category-element-%1"_s.arg(i), u"categories"_s,
                QJsonArray {u"Docs"_s, nonStrings.at(i)});
        }
        const QList<QJsonValue> nonCategories {QJsonValue(QJsonValue::Null), false, 42, u"invalid"_s};
        for (qsizetype i = 0; i < nonCategories.size(); ++i)
            add(u"categories-type-%1"_s.arg(i), u"categories"_s, nonCategories.at(i));
        const QList<QJsonValue> nonBools {QJsonValue(QJsonValue::Null), 42, u"true"_s,
            QJsonArray(), QJsonObject()};
        for (qsizetype i = 0; i < nonBools.size(); ++i)
            add(u"full-update-type-%1"_s.arg(i), u"full_update"_s, nonBools.at(i));
    }

    void malformedCollectionsAreAtomic()
    {
        QFETCH(QJsonObject, invalidFields);
        SyncStore store;
        QVERIFY(store.apply(snapshot()));
        const auto torrents = store.torrents();
        const auto serverState = store.serverState();
        const auto categories = store.categories();
        const auto tags = store.tags();
        const auto trackers = store.trackers();
        QSignalSpy changes(&store, &SyncStore::changed);
        QVERIFY(changes.isValid());

        for (const bool fullUpdate : {false, true})
        {
            QJsonObject response {{u"rid"_s, 2}, {u"full_update"_s, fullUpdate},
                {u"torrents"_s, QJsonObject {{u"b"_s, QJsonObject {{u"name"_s, u"Changed"_s}}}}},
                {u"torrents_removed"_s, QJsonArray {u"a"_s}},
                {u"server_state"_s, QJsonObject {{u"dl_info_speed"_s, 20}}},
                {u"trackers"_s, QJsonObject {{u"https://new.test/announce"_s, QJsonArray {u"b"_s}}}},
                {u"trackers_removed"_s, QJsonArray {u"https://tracker.test/announce"_s}},
                {u"categories"_s, QJsonObject {{u"New"_s, QJsonObject()}}},
                {u"categories_removed"_s, QJsonArray {u"Docs"_s}},
                {u"tags"_s, QJsonArray {u"second"_s}}, {u"tags_removed"_s, QJsonArray {u"first"_s}}};
            for (auto it = invalidFields.constBegin(); it != invalidFields.constEnd(); ++it)
                response.insert(it.key(), it.value());
            QVERIFY(!store.apply(response));
            QCOMPARE(store.responseId(), 1);
            QCOMPARE(store.torrents(), torrents);
            QCOMPARE(store.serverState(), serverState);
            QCOMPARE(store.categories(), categories);
            QCOMPARE(store.tags(), tags);
            QCOMPARE(store.trackers(), trackers);
            QVERIFY(store.hasTrackerMap());
            QCOMPARE(changes.size(), 0);
        }

        // An invalid first snapshot must not establish the full-update cursor.
        SyncStore initial;
        QSignalSpy initialChanges(&initial, &SyncStore::changed);
        auto invalidInitial = snapshot();
        for (auto it = invalidFields.constBegin(); it != invalidFields.constEnd(); ++it)
            invalidInitial.insert(it.key(), it.value());
        QVERIFY(!initial.apply(invalidInitial));
        QCOMPARE(initial.responseId(), 0);
        QVERIFY(initial.torrents().isEmpty());
        QVERIFY(initial.serverState().isEmpty());
        QVERIFY(initial.categories().isEmpty());
        QVERIFY(initial.tags().isEmpty());
        QVERIFY(initial.trackers().isEmpty());
        QVERIFY(!initial.hasTrackerMap());
        QCOMPARE(initialChanges.size(), 0);
        QVERIFY(!initial.apply({{u"rid"_s, 2}}));
        QCOMPARE(initialChanges.size(), 0);

        // A rejected patch must not prevent a later valid delta at the same rid.
        QVERIFY(store.apply({{u"rid"_s, 2}, {u"tags"_s, QJsonArray {u"second"_s}}}));
        QCOMPARE(store.responseId(), 2);
        QCOMPARE(store.tags(), (QStringList {u"first"_s, u"second"_s}));
        QCOMPARE(changes.size(), 1);
    }

    void modernSnapshotsPreservePartialAndUnknownFields()
    {
        SyncStore store;
        auto full = snapshot();
        full.insert(u"torrents"_s, QJsonObject {
            {u"a"_s, QJsonObject {{u"name"_s, u"Original"_s}, {u"future_torrent_field"_s, QJsonArray {true}}}},
            {u"b"_s, QJsonObject {{u"name"_s, u"Removed"_s}}}});
        full.insert(u"server_state"_s, QJsonObject {{u"dl_info_speed"_s, 10}, {u"future_server_field"_s, QJsonObject()}});
        full.insert(u"categories"_s, QJsonObject {
            {u"Docs"_s, QJsonObject {{u"save_path"_s, u"/srv/docs"_s}, {u"future_category_field"_s, QJsonArray {false}}}},
            {u"Removed"_s, QJsonObject()}});
        full.insert(u"future_top_level"_s, QJsonArray {QJsonValue(QJsonValue::Null), 42});
        QVERIFY(store.apply(full));
        QCOMPARE(store.categories().value(u"Docs"_s).toObject().value(u"savePath"_s).toString(), u"/srv/docs"_s);
        QVERIFY(!store.categories().value(u"Docs"_s).toObject().contains(u"save_path"_s));

        QSignalSpy changes(&store, &SyncStore::changed);
        QVERIFY(store.apply({{u"rid"_s, 2},
            {u"torrents"_s, QJsonObject {{u"a"_s, QJsonObject {{u"dlspeed"_s, 25}}}}},
            {u"torrents_removed"_s, QJsonArray {u"b"_s}},
            {u"server_state"_s, QJsonObject {{u"dl_info_speed"_s, 25}}},
            {u"trackers"_s, QJsonObject {{u"https://new.test/announce"_s, QJsonArray {u"a"_s}}}},
            {u"trackers_removed"_s, QJsonArray {u"https://tracker.test/announce"_s}},
            {u"categories"_s, QJsonObject {{u"Docs"_s, QJsonObject {{u"download_path"_s, u"/srv/incomplete"_s}}}}},
            {u"categories_removed"_s, QJsonArray {u"Removed"_s}},
            {u"tags"_s, QJsonArray {u"second"_s, u"second"_s}}, {u"tags_removed"_s, QJsonArray {u"first"_s}},
            {u"future_top_level"_s, false}}));
        QCOMPARE(store.torrents().size(), 1);
        const QJsonObject torrent = store.torrents().value(u"a"_s);
        QCOMPARE(torrent.value(u"name"_s).toString(), u"Original"_s);
        QCOMPARE(torrent.value(u"dlspeed"_s).toInt(), 25);
        QCOMPARE(torrent.value(u"future_torrent_field"_s), QJsonValue(QJsonArray {true}));
        QCOMPARE(store.serverState().value(u"future_server_field"_s), QJsonValue(QJsonObject()));
        const QJsonObject category = store.categories().value(u"Docs"_s).toObject();
        QCOMPARE(category.value(u"savePath"_s).toString(), u"/srv/docs"_s);
        QCOMPARE(category.value(u"download_path"_s).toString(), u"/srv/incomplete"_s);
        QCOMPARE(category.value(u"future_category_field"_s), QJsonValue(QJsonArray {false}));
        QCOMPARE(store.categories().size(), 1);
        QCOMPARE(store.tags(), QStringList {u"second"_s});
        QCOMPARE(store.trackers(), (QJsonObject {{u"https://new.test/announce"_s, QJsonArray {u"a"_s}}}));
        QVERIFY(store.hasTrackerMap());
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().at(0).toStringList(), QStringList {u"a"_s});
        QCOMPARE(changes.first().at(1).toStringList(), QStringList {u"b"_s});

        QVERIFY(store.apply({{u"rid"_s, 3}, {u"full_update"_s, true},
            {u"torrents"_s, QJsonObject()}, {u"server_state"_s, QJsonObject()},
            {u"trackers"_s, QJsonObject()}, {u"categories"_s, QJsonObject()},
            {u"tags"_s, QJsonArray()}}));
        QVERIFY(store.torrents().isEmpty());
        QVERIFY(store.serverState().isEmpty());
        QVERIFY(store.categories().isEmpty());
        QVERIFY(store.tags().isEmpty());
        QVERIFY(store.trackers().isEmpty());
        QVERIFY(store.hasTrackerMap());
        QVERIFY(store.apply({{u"rid"_s, 4}}));
        QCOMPARE(store.responseId(), 4);
    }

    void removalsPreserveChangedOrder_data()
    {
        QTest::addColumn<bool>("fullUpdate");
        QTest::newRow("delta") << false;
        QTest::newRow("full") << true;
    }

    void removalsPreserveChangedOrder()
    {
        QFETCH(bool, fullUpdate);
        SyncStore store;
        auto full = snapshot();
        full.insert(u"torrents"_s, QJsonObject {{u"a"_s, QJsonObject()}, {u"b"_s, QJsonObject()},
            {u"c"_s, QJsonObject()}, {u"old"_s, QJsonObject()}});
        QVERIFY(store.apply(full));
        QSignalSpy changes(&store, &SyncStore::changed);
        QVERIFY(store.apply({{u"rid"_s, 2}, {u"full_update"_s, fullUpdate},
            {u"torrents"_s, QJsonObject {{u"a"_s, QJsonObject()}, {u"b"_s, QJsonObject()},
                {u"c"_s, QJsonObject()}, {u"d"_s, QJsonObject()}, {u"e"_s, QJsonObject()}}},
            {u"torrents_removed"_s, QJsonArray {u"d"_s, u"b"_s, u"d"_s, u"missing"_s}}}));
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().at(0).toStringList(), (QStringList {u"a"_s, u"c"_s, u"e"_s}));
        const QStringList expectedRemoved = fullUpdate ? QStringList {u"old"_s, u"d"_s, u"b"_s}
            : QStringList {u"d"_s, u"b"_s};
        QCOMPARE(changes.first().at(1).toStringList(), expectedRemoved);
        QVERIFY(store.torrents().contains(u"a"_s));
        QVERIFY(store.torrents().contains(u"c"_s));
        QVERIFY(store.torrents().contains(u"e"_s));
        QCOMPARE(store.torrents().contains(u"old"_s), !fullUpdate);
        QVERIFY(!store.torrents().contains(u"b"_s));
        QVERIFY(!store.torrents().contains(u"d"_s));
        QCOMPARE(store.torrents().size(), fullUpdate ? 3 : 4);
    }

    void tagMembershipPreservesOrderAndRemovalPrecedence()
    {
        SyncStore store;
        auto full = snapshot();
        full.insert(u"tags"_s, QJsonArray {u"first"_s, u"Docs"_s, u"docs"_s, u"first"_s});
        QVERIFY(store.apply(full));
        QCOMPARE(store.tags(), (QStringList {u"first"_s, u"Docs"_s, u"docs"_s}));
        QSignalSpy changes(&store, &SyncStore::changed);
        QVERIFY(store.apply({{u"rid"_s, 2},
            {u"tags"_s, QJsonArray {u"docs"_s, u"new1"_s, u"Docs"_s, u"new2"_s,
                u"new1"_s, u"first"_s, u"removeMe"_s}},
            {u"tags_removed"_s, QJsonArray {u"Docs"_s, u"new2"_s, u"new2"_s,
                u"missing"_s, u"removeMe"_s}}}));
        QCOMPARE(store.tags(), (QStringList {u"first"_s, u"docs"_s, u"new1"_s}));
        QCOMPARE(changes.size(), 1);
        QVERIFY(changes.first().at(0).toStringList().isEmpty());
        QVERIFY(changes.first().at(1).toStringList().isEmpty());

        QVERIFY(store.apply({{u"rid"_s, 3}, {u"full_update"_s, true},
            {u"tags"_s, QJsonArray {u"z"_s, u"y"_s, u"z"_s, u"Docs"_s, u"docs"_s}},
            {u"tags_removed"_s, QJsonArray {u"y"_s}}}));
        QCOMPARE(store.tags(), (QStringList {u"z"_s, u"Docs"_s, u"docs"_s}));
    }

    void legacyCategoriesAndOmittedCollectionsRemainValid()
    {
        SyncStore store;
        QVERIFY(store.apply({{u"rid"_s, 1}, {u"full_update"_s, true},
            {u"categories"_s, QJsonArray {u"Docs"_s, u"Legacy"_s}}}));
        QVERIFY(!store.hasTrackerMap());
        QCOMPARE(store.categories(), (QJsonObject {{u"Docs"_s, QJsonObject()}, {u"Legacy"_s, QJsonObject()}}));
        QVERIFY(store.apply({{u"rid"_s, 2}, {u"full_update"_s, false},
            {u"categories"_s, QJsonArray {u"New"_s}}, {u"categories_removed"_s, QJsonArray {u"Legacy"_s}}}));
        QCOMPARE(store.categories(), (QJsonObject {{u"Docs"_s, QJsonObject()}, {u"New"_s, QJsonObject()}}));
        QVERIFY(store.apply({{u"rid"_s, 3}, {u"trackers"_s, QJsonObject()}}));
        QVERIFY(store.hasTrackerMap());
        QVERIFY(store.apply({{u"rid"_s, 4}, {u"full_update"_s, true}, {u"categories"_s, QJsonArray()}}));
        QVERIFY(store.categories().isEmpty());
        QVERIFY(!store.hasTrackerMap());
        QVERIFY(store.apply({{u"rid"_s, 5}, {u"future_collection"_s, QJsonObject {{u"any"_s, QJsonArray {false, 1}}}}}));
        QCOMPARE(store.responseId(), 5);
    }
};

QTEST_APPLESS_MAIN(SyncStoreChecks)
#include "sync_store_checks.moc"
