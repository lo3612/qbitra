// SPDX-License-Identifier: GPL-3.0-or-later

#include <QTest>

#include "remote/apiprofile.h"
#include "remote/resourceoperations.h"

using namespace Qt::Literals::StringLiterals;
using Remote::APIProfile;
using Remote::Operation;

class ResourceOperationsChecks final : public QObject
{
    Q_OBJECT

private slots:
    void webSeedURLsAreValidatedBeforeSubmission()
    {
        const auto profile = APIProfile::fromVersions(u"5.3.1"_s, u"2.16.2"_s);
        QVERIFY(profile);
        const QString hash(40, u'a');
        const QString first = u"https://example.test/path%2B?q=%25"_s;
        const QString second = u"http://例子.test/文档"_s;

        QVERIFY(Remote::validResourceParameters(Operation::AddWebSeeds,
            {{u"hash"_s, hash}, {u"urls"_s, first + u'|' + second}}, *profile));
        QVERIFY(Remote::validResourceParameters(Operation::RemoveWebSeeds,
            {{u"hash"_s, hash}, {u"urls"_s, first}}, *profile));
        QVERIFY(Remote::validResourceParameters(Operation::EditWebSeed,
            {{u"hash"_s, hash}, {u"origUrl"_s, first}, {u"newUrl"_s, second}}, *profile));

        for (const QString &urls : {u"https://user:password@example.test/a"_s,
            u"https://example.test/a|not-a-separate-url"_s, u"https://example.test/a||https://example.test/b"_s,
            u"javascript:alert(1)"_s, u"https:///missing-host"_s})
        {
            QVERIFY(!Remote::validResourceParameters(Operation::AddWebSeeds,
                {{u"hash"_s, hash}, {u"urls"_s, urls}}, *profile));
        }

        const QString existing = u"https://user:password@example.test/a"_s;
        QVERIFY(Remote::validResourceParameters(Operation::RemoveWebSeeds,
            {{u"hash"_s, hash}, {u"urls"_s, existing + u'|' + first}}, *profile));
        QVERIFY(Remote::validResourceParameters(Operation::EditWebSeed,
            {{u"hash"_s, hash}, {u"origUrl"_s, existing}, {u"newUrl"_s, second}}, *profile));
        QVERIFY(!Remote::validResourceParameters(Operation::EditWebSeed,
            {{u"hash"_s, hash}, {u"origUrl"_s, first}, {u"newUrl"_s, existing}}, *profile));
        QVERIFY(!Remote::validResourceParameters(Operation::EditWebSeed,
            {{u"hash"_s, hash}, {u"origUrl"_s, first}, {u"newUrl"_s, u"https://example.test/a|b"_s}}, *profile));
        QVERIFY(!Remote::validResourceParameters(Operation::EditWebSeed,
            {{u"hash"_s, hash}, {u"origUrl"_s, u"https://example.test/a|b"_s}, {u"newUrl"_s, second}}, *profile));
        for (const QString &urls : {u"https://example.test/a|not-a-separate-url"_s,
            u"https://example.test/a||https://example.test/b"_s, u"javascript:alert(1)"_s, u"https:///missing-host"_s})
        {
            QVERIFY(!Remote::validResourceParameters(Operation::RemoveWebSeeds,
                {{u"hash"_s, hash}, {u"urls"_s, urls}}, *profile));
        }
    }
};

QTEST_GUILESS_MAIN(ResourceOperationsChecks)
#include "resource_operations_checks.moc"
