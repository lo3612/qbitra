// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QJsonObject>
#include <QJsonArray>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSplitter>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTreeView>
#include <QDebug>
#include <QStyle>
#include <algorithm>
#include <QStyledItemDelegate>
#include "remote/mainwindow.h"
#include "remote/transferlistmodel.h"
#include "remote/transferlistproxy.h"
#include "remote/syncstore.h"
using namespace Qt::Literals::StringLiterals;
using namespace Remote;
class ProbeDelegate : public QStyledItemDelegate {
public:
    QAbstractItemDelegate *original;
    mutable QHash<int,qint64> timeNs, counts;
    ProbeDelegate(QAbstractItemDelegate *delegate,QObject *parent):QStyledItemDelegate(parent),original(delegate) {}
    void paint(QPainter *p,const QStyleOptionViewItem &o,const QModelIndex &i) const override {
        QElapsedTimer t;t.start(); original->paint(p,o,i);
        timeNs[i.column()]+=t.nsecsElapsed(); ++counts[i.column()];
    }
    QSize sizeHint(const QStyleOptionViewItem &o,const QModelIndex &i) const override { return original->sizeHint(o,i); }
};
class ProbeApplication : public QApplication
{
public:
    using QApplication::QApplication;
    bool measuring=false;
    QHash<QString,qint64> eventNs, maxNs;
    bool notify(QObject *receiver, QEvent *event) override
    {
        if (!measuring || ((event->type()!=QEvent::Paint) && (event->type()!=QEvent::Resize)
            && (event->type()!=QEvent::UpdateRequest)))
            return QApplication::notify(receiver,event);
        const QString key=QString::fromLatin1(receiver->metaObject()->className()) + u':' + receiver->objectName() + u":" + (receiver->parent() ? receiver->parent()->objectName() : QString())
            + u':' + QString::number(event->type());
        QElapsedTimer timer;timer.start();
        bool result=QApplication::notify(receiver,event);
        const auto ns=timer.nsecsElapsed();
        eventNs[key]+=ns;
        maxNs[key]=qMax(maxNs[key],ns);
        return result;
    }
};
int main(int argc, char **argv)
{
    ProbeApplication app(argc,argv);
    const int count=(qEnvironmentVariableIsEmpty("QBITRA_PERF_ROWS") ? 5000 : qEnvironmentVariableIntValue("QBITRA_PERF_ROWS"));
    QTemporaryDir dir;
    QSettings settings(dir.filePath(u"ui.ini"_s),QSettings::IniFormat);
    settings.setValue(u"GUI/CloseToTray"_s,false);
    Connection connection;
    MainWindow window(&connection,nullptr,&settings);
    auto *store=const_cast<SyncStore *>(connection.store());
    auto *view=window.taskView();
    auto *delegate=new ProbeDelegate(view->itemDelegate(),view);
    if (!qEnvironmentVariableIsEmpty("QBITRA_PERF_DIAGNOSTICS")) view->setItemDelegate(delegate);
    window.resize(1280,850);
    window.show();
    QJsonObject torrents, patch;
    for(int i=0;i<count;++i)
    {
        const QString id=QString::number(i,16).rightJustified(40,u'0');
        torrents.insert(id,QJsonObject{{u"name"_s,u"Task %1"_s.arg(i)},{u"state"_s,u"downloading"_s},
            {u"size"_s,1073741824.},{u"progress"_s,0.3},{u"dlspeed"_s,10000+i},
            {u"category"_s,u"Group%1/Sub%2"_s.arg(i%30).arg(i%120)},
            {u"tags"_s,u"tag%1, label%2"_s.arg(i%50).arg(i%200)},
            {u"tracker"_s,u"https://tracker%1.example/announce"_s.arg(i%30)}});
        patch.insert(id,QJsonObject{{u"dlspeed"_s,20000+i},{u"progress"_s,0.4}});
    }
    QElapsedTimer timer;
    timer.start();
    store->apply({{u"rid"_s,1},{u"full_update"_s,true},{u"torrents"_s,torrents}});
    qInfo()<<"rows"<<count<<"initial_ms"<<timer.elapsed();
    auto *pages=window.findChild<QStackedWidget *>(u"transferListPages"_s);
    pages->setCurrentWidget(view);
    app.processEvents();
    view->selectionModel()->select(view->model()->index(30,0),QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
    QSignalSpy layouts(window.taskProxy(),&QAbstractItemModel::layoutChanged);
    QSignalSpy changes(window.taskModel(),&QAbstractItemModel::dataChanged);
    timer.restart();
    store->apply({{u"rid"_s,2},{u"torrents"_s,patch}});
    qInfo()<<"delta_ms"<<timer.elapsed()<<"source_changes"<<changes.size()<<"proxy_layouts"<<layouts.size();
    pages->setCurrentWidget(view);
    app.processEvents();
    if (!qEnvironmentVariableIsEmpty("QBITRA_PERF_DIAGNOSTICS"))
    {
        for(int role : {int(Qt::DisplayRole),int(Qt::ForegroundRole),int(Qt::DecorationRole),int(Qt::TextAlignmentRole)})
        {
            timer.restart();
            for(int repeat=0;repeat<100;++repeat)
                for(int row=0;row<30;++row)
                    for(int col=0;col<15;++col)
                        view->model()->index(row,col).data(role);
            qInfo()<<"data_role"<<role<<"45000_calls_ms"<<timer.elapsed();
        }
        qInfo()<<"style"<<app.style()->objectName();
    }
    const QString capture=qEnvironmentVariable("QBITRA_PERF_CAPTURE");
    if (!capture.isEmpty()) window.grab().save(capture);
    app.measuring=!qEnvironmentVariableIsEmpty("QBITRA_PERF_DIAGNOSTICS");
    timer.restart();
    auto *vertical=window.findChild<QSplitter *>(u"detailsSplitter"_s);
    auto *horizontal=qobject_cast<QSplitter *>(vertical->parentWidget());
    qint64 worst=0;
    for(int i=0;i<60;++i)
    {
        QElapsedTimer frame;frame.start();
        view->verticalScrollBar()->setValue((i*113)%qMax(1,view->verticalScrollBar()->maximum()));
        view->horizontalScrollBar()->setValue((i*73)%qMax(1,view->horizontalScrollBar()->maximum()));
        vertical->setSizes({300+(i%10)*4,200-(i%10)*4});
        horizontal->setSizes({220+(i%10)*3,900-(i%10)*3});
        app.processEvents();
        view->viewport()->repaint();
        worst=qMax(worst,frame.elapsed());
    }
    qInfo()<<"60_interaction_frames_ms"<<timer.elapsed()<<"worst_frame_ms"<<worst;
    for (int mode=0; !qEnvironmentVariableIsEmpty("QBITRA_PERF_DIAGNOSTICS") && (mode<4); ++mode)
    {
        timer.restart();
        qint64 worst=0;
        for (int i=0;i<60;++i)
        {
            QElapsedTimer frame; frame.start();
            if(mode==0) view->verticalScrollBar()->setValue((i*113)%qMax(1,view->verticalScrollBar()->maximum()));
            if(mode==1) view->horizontalScrollBar()->setValue((i*73)%qMax(1,view->horizontalScrollBar()->maximum()));
            if(mode==2) vertical->setSizes({300+(i%10)*4,200-(i%10)*4});
            if(mode==3) horizontal->setSizes({220+(i%10)*3,900-(i%10)*3});
            app.processEvents();
            view->viewport()->repaint();
            worst=qMax(worst,frame.elapsed());
        }
        qInfo()<<"mode"<<mode<<"60_frames_ms"<<timer.elapsed()<<"worst_ms"<<worst;
    }
    if (!qEnvironmentVariableIsEmpty("QBITRA_PERF_DIAGNOSTICS"))
    {
        for(int mode=0;mode<4;++mode)
        {
            QList<qint64> frames;
            for(int i=0;i<120;++i)
            {
                QElapsedTimer frame; frame.start();
                if(mode==0) view->verticalScrollBar()->setValue((i*113)%qMax(1,view->verticalScrollBar()->maximum()));
                if(mode==1) view->horizontalScrollBar()->setValue((i*73)%qMax(1,view->horizontalScrollBar()->maximum()));
                if(mode==2) vertical->setSizes({300+(i%20)*4,200-(i%20)*4});
                if(mode==3) horizontal->setSizes({220+(i%20)*3,900-(i%20)*3});
                app.processEvents();
                QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);
                frames.append(frame.nsecsElapsed()/1000);
            }
            std::sort(frames.begin(),frames.end());
            qInfo()<<"single_paint_mode"<<mode<<"median_us"<<frames.at(60)<<"p95_us"<<frames.at(114)<<"worst_us"<<frames.last();
        }
    }
    app.measuring=false;
    for(auto it=app.eventNs.cbegin();it!=app.eventNs.cend();++it)
        if(app.maxNs.value(it.key())>1000000)
            qInfo()<<"event_total_ms"<<it.value()/1000000<<"worst_ms"<<app.maxNs.value(it.key())/1000000<<it.key();
    for(auto it=delegate->timeNs.cbegin();it!=delegate->timeNs.cend();++it)
        qInfo()<<"column"<<it.key()<<"total_ms"<<it.value()/1000000<<"count"<<delegate->counts.value(it.key());
    return 0;
}
