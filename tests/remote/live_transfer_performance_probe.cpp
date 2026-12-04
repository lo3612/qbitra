// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>
#include <QDebug>
#include <algorithm>
#include "remote/mainwindow.h"
#include "remote/transferlistmodel.h"
#include "remote/transferlistproxy.h"
#include "remote/syncstore.h"
using namespace Qt::Literals::StringLiterals;
using namespace Remote;
namespace {
QString id(int row) { return QString::number(row,16).rightJustified(40,u'0'); }
QJsonObject dynamicFields(int row,int tick) {
    const double n=row+tick*10007;
    return {{u"progress"_s, .1+(tick%8)*.1+row*.000001},
        {u"num_seeds"_s,row%20+tick},{u"num_leechs"_s,row%11+tick},
        {u"num_complete"_s,row%23+tick+100},{u"num_incomplete"_s,row%17+tick+100},
        {u"dlspeed"_s,10000+n},{u"upspeed"_s,1000+n},
        {u"eta"_s,100000+n},{u"ratio"_s,1.+n*.0001},{u"popularity"_s,n*.0001},
        {u"downloaded"_s,1000000+n},{u"uploaded"_s,500000+n},
        {u"downloaded_session"_s,100000+n},{u"uploaded_session"_s,50000+n},
        {u"amount_left"_s,800000000-n},{u"time_active"_s,1000+n},
        {u"seeding_time"_s,100+n},{u"completed"_s,200000000+n},
        {u"seen_complete"_s,1796000000+n},{u"last_activity"_s,1796000000+n},
        {u"availability"_s,1.+n*.0001},{u"reannounce"_s,100+tick+row%500}};
}
QJsonObject fullFields(int row,int tick) {
    auto fields=dynamicFields(row,tick);
    const QString suffix=QString::number(tick);
    const QJsonObject metadata {
        {u"priority"_s,1+(row+tick*113)%5000},
        {u"name"_s,u"Task %1 snapshot %2"_s.arg(row).arg(tick)},
        {u"size"_s,1073741824.+tick*10000+row},{u"total_size"_s,2147483648.+tick*10000+row},
        {u"state"_s,tick%2 ? u"downloading"_s : u"uploading"_s},
        {u"category"_s,u"Group%1/Sub%2"_s.arg((row+tick)%30).arg((row+tick)%120)},
        {u"tags"_s,u"tag%1, label%2"_s.arg((row+tick)%50).arg((row+tick)%200)},
        {u"added_on"_s,1795000000+tick+row},{u"completion_on"_s,1795500000+tick+row},
        {u"tracker"_s,u"https://tracker%1.example/announce"_s.arg((row+tick)%30)},
        {u"dl_limit"_s,10000000+tick+row},{u"up_limit"_s,1000000+tick+row},
        {u"save_path"_s,u"C:/Downloads/"_s+suffix},{u"download_path"_s,u"C:/Incomplete/"_s+suffix},
        {u"max_ratio"_s,2.+tick*.01+row*.00001},
        {u"infohash_v1"_s,id(row+tick*5000)},{u"infohash_v2"_s,id(row+tick*5000).rightJustified(64,u'0')},
        {u"private"_s,bool(tick%2)},{u"creation_date"_s,1794000000+tick+row}};
    for(auto it=metadata.begin();it!=metadata.end();++it) fields.insert(it.key(),it.value());
    return fields;
}
void summary(const char *label,QList<qint64> values) {
    if(values.isEmpty()) return;
    std::sort(values.begin(),values.end());
    qInfo()<<label<<"n"<<values.size()<<"median_us"<<values.at(values.size()/2)
        <<"p95_us"<<values.at((values.size()-1)*95/100)<<"worst_us"<<values.last();
}
}
int main(int argc,char **argv) {
    QApplication app(argc,argv);
    constexpr int count=5000;
    const int duration=qEnvironmentVariableIntValue("QBITRA_LIVE_DURATION_MS")>0
        ? qEnvironmentVariableIntValue("QBITRA_LIVE_DURATION_MS") : 6000;
    const bool speedSort=!qEnvironmentVariableIsEmpty("QBITRA_LIVE_SPEED_SORT");
    // Generate payloads before measurement; simulate already parsed API replies.
    QList<QJsonObject> dynamicPatches,fullPatches;
    for(int tick=0;tick<8;++tick) {
        QJsonObject dynamic,full;
        for(int row=0;row<count;++row) {
            dynamic.insert(id(row),dynamicFields(row,tick));
            full.insert(id(row),fullFields(row,tick));
        }
        dynamicPatches.append(dynamic);fullPatches.append(full);
    }
    qInfo()<<"rows"<<count<<"duration_per_mode_ms"<<duration<<"sort"<<(speedSort?"speed":"name")
        <<"payload_generation_and_network_and_JSON_parse_excluded";
    for(int scenario=0;scenario<3;++scenario) {
        QTemporaryDir dir;
        QSettings settings(dir.filePath(u"ui.ini"_s),QSettings::IniFormat);
        settings.setValue(u"GUI/CloseToTray"_s,false);
        Connection connection;
        MainWindow window(&connection,nullptr,&settings);
        auto *store=const_cast<SyncStore *>(connection.store());
        auto *view=window.taskView();
        window.resize(1280,850);window.show();
        int rid=1;
        if(!store->apply({{u"rid"_s,rid++},{u"full_update"_s,true},{u"torrents"_s,fullPatches.first()}})) return 1;
        auto *pages=window.findChild<QStackedWidget *>(u"transferListPages"_s);
        pages->setCurrentWidget(view);
        view->sortByColumn(speedSort ? TransferListModel::TR_DLSPEED : TransferListModel::TR_NAME,Qt::AscendingOrder);
        view->selectionModel()->select(view->model()->index(30,0),QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        QTest::qWait(100);
        auto *vertical=window.findChild<QSplitter *>(u"detailsSplitter"_s);
        auto *horizontal=qobject_cast<QSplitter *>(vertical->parentWidget());
        QElapsedTimer syncClock;
        qint64 beforeModel = 0;
        qint64 throughModel = 0;
        QObject::connect(window.taskModel(), &TransferListModel::synchronizationStarted, &window,
            [&] { beforeModel = syncClock.nsecsElapsed() / 1000; });
        QObject::connect(window.taskModel(), &TransferListModel::synchronizationFinished, &window,
            [&] { throughModel = syncClock.nsecsElapsed() / 1000; });
        const int interval=(scenario==2) ? 250 : 1000;
        const auto &patches=(scenario==0) ? dynamicPatches : fullPatches;
        int tick=0;
        for(int mode=0;mode<4;++mode) {
            QList<qint64> frames,applyTimes,updatePaintTimes,mergeTimes,modelTimes;
            int slowFrames=0,steps=0;
            QElapsedTimer clock;clock.start();
            qint64 nextFrame=0,nextSync=interval,lastPresented=0;
            while(clock.elapsed()<duration) {
                const qint64 now=clock.elapsed();
                if(now<nextFrame && now<nextSync) { QTest::qWait(1);continue; }
                const bool update=now>=nextSync;
                QElapsedTimer work;work.start();
                if(update) {
                    ++tick;
                    syncClock.start();
                    if(!store->apply({{u"rid"_s,rid++},{u"torrents"_s,patches.at(tick%patches.size())}})) return 2;
                    applyTimes.append(work.nsecsElapsed()/1000);
                    mergeTimes.append(beforeModel);
                    modelTimes.append(throughModel - beforeModel);
                    nextSync+=interval;
                    pages->setCurrentWidget(view);
                }
                if(mode==0) view->verticalScrollBar()->setValue((steps*113)%qMax(1,view->verticalScrollBar()->maximum()));
                if(mode==1) view->horizontalScrollBar()->setValue((steps*73)%qMax(1,view->horizontalScrollBar()->maximum()));
                if(mode==2) vertical->setSizes({300+(steps%20)*4,200-(steps%20)*4});
                if(mode==3) horizontal->setSizes({220+(steps%20)*3,900-(steps%20)*3});
                app.processEvents();
                QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);
                const qint64 presented=clock.nsecsElapsed()/1000;
                if(lastPresented>0) {
                    frames.append(presented-lastPresented);
                    slowFrames+=(presented-lastPresented)>25000;
                }
                lastPresented=presented;
                if(update) updatePaintTimes.append(work.nsecsElapsed()/1000);
                ++steps;nextFrame=now+16;
            }
            qInfo()<<"scenario"<<scenario<<"interval_ms"<<interval<<"mode"<<mode
                <<"frames_over_25ms"<<slowFrames<<"row_count"<<view->model()->rowCount();
            summary("presentation_gap",frames);
            summary("sync_apply",applyTimes);
            summary("store_merge",mergeTimes);
            summary("model_and_sidebar",modelTimes);
            summary("sync_plus_paint",updatePaintTimes);
        }
    }
    return 0;
}
