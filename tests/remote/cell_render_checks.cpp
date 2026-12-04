// SPDX-License-Identifier: GPL-3.0-or-later

#include <QtTest>
#include <limits>
#include <QHelpEvent>
#include <QJsonObject>
#include <QPainter>
#include <QSettings>
#include <QStyleOptionViewItem>
#include <QTemporaryDir>
#include <QToolTip>
#include <QTreeView>
#include "gui/transferlistdelegate.h"
#include "gui/properties/downloadedpiecesbar.h"
#include "referencetransferlistdelegate.h"
#include "remote/appearance.h"
#include "remote/syncstore.h"
#include "remote/transferlistmodel.h"
using namespace Qt::Literals::StringLiterals;
using namespace Remote;
class CellRenderChecks : public QObject {
    Q_OBJECT
private:
    QImage render(QAbstractItemDelegate &delegate,const QModelIndex &index,QStyleOptionViewItem option,qreal dpr) {
        QImage image(QSize(300*dpr,100*dpr),QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(dpr);
        image.fill(option.palette.color(QPalette::Base));
        QPainter painter(&image);
        delegate.paint(&painter,option,index);
        return image;
    }
private slots:
    void pieceGeometryRejectsOverflow() {
        PiecesBarInfo info;
        info.setGeometry(1025, 512, 3);
        QVERIFY(info.isValid());
        QCOMPARE(info.pieceSize(2), 1);
        info.setGeometry(1048576, qint64(1) << 62, 3);
        QVERIFY(!info.isValid());
        QCOMPARE(info.pieceSize(2), 0);
        const qint64 maximum = std::numeric_limits<qint64>::max();
        info.setGeometry(maximum, 1, 0);
        QVERIFY(!info.isValid());
        info.setGeometry(maximum, maximum, 0);
        QVERIFY(info.isValid());
        QCOMPARE(info.pieceCount(), 1);
        QCOMPARE(info.pieceSize(0), maximum);
        info.setGeometry(maximum, qint64(1) << 62, 0);
        QVERIFY(info.isValid());
        QCOMPARE(info.pieceCount(), 2);
        QCOMPARE(info.pieceSize(1), (qint64(1) << 62) - 1);
    }
    void pieceTooltipEscapesFileNames() {
        PiecesBarInfo info;
        info.setGeometry(512, 512, 1);
        const QString path = u"<b>part&one</b>.bin"_s;
        info.setFiles({{path, 512, u"512 B"_s, {0, 0}}});
        DownloadedPiecesBar bar(nullptr);
        bar.resize(400, 40);
        bar.setInfo(info);
        bar.setProgress(QBitArray(1, true), QBitArray(1, true));
        bar.show();
        QTest::qWait(20);
        QTest::keyPress(bar.windowHandle(), Qt::Key_Shift, Qt::ShiftModifier);
        const QPoint position(20, 20);
        QHelpEvent event(QEvent::ToolTip, position, bar.mapToGlobal(position));
        QApplication::sendEvent(&bar, &event);
        QTest::keyRelease(bar.windowHandle(), Qt::Key_Shift);
        const QString text = QToolTip::text();
        QVERIFY(text.contains(path.toHtmlEscaped()));
        QVERIFY(!text.contains(path));
        const qsizetype tableEnd = text.indexOf(u"</table>");
        const qsizetype bodyEnd = text.indexOf(u"</body>");
        QVERIFY(tableEnd >= 0);
        QVERIFY(bodyEnd >= 0);
        QVERIFY(tableEnd < bodyEnd);
        QToolTip::hideText();
    }
    void cachedPixelsMatchOriginal_data() {
        QTest::addColumn<qreal>("dpr");
        QTest::addColumn<bool>("dark");
        for (qreal dpr : {1.,1.25,1.5,2.})
            for(bool dark : {false,true})
                QTest::newRow(qPrintable(QString::number(dpr)+(dark ? "dark" : "light")))<<dpr<<dark;
    }
    void cachedPixelsMatchOriginal() {
        QFETCH(qreal,dpr); QFETCH(bool,dark);
        QTemporaryDir dir;
        QSettings settings(dir.filePath(u"ui.ini"_s),QSettings::IniFormat);
        initializeAppearance(&settings);
        setColorScheme(dark ? ColorScheme::Dark : ColorScheme::Light);
        SyncStore store;
        TransferListModel model(&store);
        QVERIFY(store.apply({{u"rid"_s,1},{u"full_update"_s,true},{u"torrents"_s,
            QJsonObject{{u"a"_s,QJsonObject{{u"name"_s,u"Long torrent name 日本語 中文 English"_s},
            {u"state"_s,u"downloading"_s},{u"progress"_s,.375},{u"size"_s,1073741824.},
            {u"dlspeed"_s,123456},{u"upspeed"_s,1000},{u"tags"_s,u"one, two"_s},
            {u"category"_s,u"Parent/Child"_s}}}}}}));
        QTreeView view;
        view.setModel(&model);
        TransferListDelegate cached(&view);
        ReferenceTransferListDelegate reference(&view);
        int mismatch=0;
        for(int variant=0;variant<8;++variant) {
            QStyleOptionViewItem option;
            option.initFrom(&view);
            option.widget=&view;
            option.rect=QRect(13,17,variant%2 ? 87 : 180,24);
            option.state|=QStyle::State_Enabled|QStyle::State_Active;
            if(variant&1) option.state|=QStyle::State_Selected;
            if(variant&2) option.state|=QStyle::State_HasFocus;
            if(variant&4) option.direction=Qt::RightToLeft;
            for(int col=0;col<model.columnCount();++col) {
                auto index=model.index(0,col);
                auto expected=render(reference,index,option,dpr);
                auto first=render(cached,index,option,dpr);
                auto second=render(cached,index,option,dpr);
                QCOMPARE(first,second);
                if(expected!=second) {
                    ++mismatch;
                    if(mismatch==1) {
                        const QString prefix=qEnvironmentVariable("QBITRA_RENDER_CAPTURE");
                        if(!prefix.isEmpty()) {
                            expected.save(prefix+u"-expected.png"_s);
                            second.save(prefix+u"-actual.png"_s);
                        }
                        qWarning()<<"first mismatch column"<<col<<"variant"<<variant;
                    }
                }
            }
        }
        QCOMPARE(mismatch,0);
    }
    void contentAndPresentationChanges() {
        SyncStore store;
        TransferListModel model(&store);
        QTreeView view;
        view.setModel(&model);
        TransferListDelegate cached(&view);
        ReferenceTransferListDelegate reference(&view);
        const QStringList states {u"downloading"_s,u"stoppedDL"_s,u"uploading"_s,u"error"_s};
        for(int update=0;update<8;++update) {
            QVERIFY(store.apply({{u"rid"_s,update+1},{u"full_update"_s,true},{u"torrents"_s,
                QJsonObject{{u"a"_s,QJsonObject{{u"name"_s,u"Task %1"_s.arg(update)},
                {u"state"_s,states.at(update%4)},{u"progress"_s,update*.1},
                {u"dlspeed"_s,10000+update}}}}}}));
            if(update==3) view.setStyleSheet(u"QTreeView::item:selected { background: #884433; color: #ffffff; }"_s);
            if(update==5) { QFont font=view.font();font.setPointSize(font.pointSize()+2);view.setFont(font); }
            cached.setProgressBarFollowsTextColor(update%2);
            reference.setProgressBarFollowsTextColor(update%2);
            QStyleOptionViewItem option;
            option.initFrom(&view);option.widget=&view;
            option.rect=QRect(13,17,180,30);
            option.state|=QStyle::State_Enabled|QStyle::State_Selected;
            for(int col : {TransferListModel::TR_NAME,TransferListModel::TR_PROGRESS,TransferListModel::TR_DLSPEED}) {
                auto index=model.index(0,col);
                auto expected=render(reference,index,option,1.);
                const auto actual=render(cached,index,option,1.);
                if (actual!=expected) {
                    qWarning()<<"content mismatch"<<update<<col;
                    const QString prefix=qEnvironmentVariable("QBITRA_RENDER_CAPTURE");
                    if(!prefix.isEmpty()) { expected.save(prefix+u"-expected.png"_s);actual.save(prefix+u"-actual.png"_s); }
                }
                QCOMPARE(actual,expected);
                QCOMPARE(render(cached,index,option,1.),expected);
            }
        }
    }
};
QTEST_MAIN(CellRenderChecks)
#include "cell_render_checks.moc"
