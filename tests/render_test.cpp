#include "layer.h"
#include <QApplication>
#include <QDir>
#include <QFontDatabase>
#include <QImage>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace tempoaxis;
namespace {
#define REQUIRE(condition) do{if(!(condition)){fprintf(stderr,"Failed at %d: %s\n",__LINE__,#condition);return false;}}while(0)
Score example(){
    Score s;
    for(int i=0;i<128;++i){
        const double step=i<32?0.625:0.5;
        const int n=i%8==0?3:4;
        Bar b{i+1,s.duration,s.duration+n*step,{}};
        for(int k=0;k<n;++k)b.beats.append({b.seconds+k*step,k+1});
        s.bars.push_back(b);s.duration=b.endSeconds;
    }
    return s;
}
bool checkPixels(const Grid &g){
    for(const auto ratio:{1.,1.25,1.5,2.}){
        const QRect r(0,0,1280,30);
        QImage reference(QSize(int(r.width()*ratio),int(std::ceil(r.height()*ratio))),QImage::Format_RGB32);
        reference.setDevicePixelRatio(ratio);
        reference.fill(Qt::black);
        QImage actual=reference.copy();
        RulerLayer layer;Projection prev;
        QVector<LabelHit> labels;
        for(int k=0;k<116;++k) {
            const auto scale=k<49?2.:k<88?0.09375:8.;
            const auto frame=k<49?2450+k:k<88?4520+k*7:11550+k-88;
            Projection m{260,1000,k<49?4900.:k<88?5.:92400.,scale,-1,frame};
            m.playhead=m.x(double(frame));
            auto dirty=RulerLayer::damage(r,prev,m);
            {
                QPainter p(&reference);p.setFont(qApp->font());RulerLayer::draw(p,r,m,g,1,&labels);
            }
            if(!dirty.empty()){
                QPainter p(&actual);p.setFont(qApp->font());
                if(!dirty.all)p.setClipRegion(dirty.region(r));
                layer.paint(p,r,m,g,1,dirty.region(r).boundingRect());
            }
            if(reference!=actual) {
                int errors=0;QRect bounds;
                for(int y=0;y<reference.height();++y)for(int x=0;x<reference.width();++x)
                    if(reference.pixel(x,y)!=actual.pixel(x,y)){
                        ++errors;bounds|=QRect(x,y,1,1);
                    }
                fprintf(stderr,"DPR %.2f frame %lld: %d differing pixels, rect %d %d %d %d\n",
                        ratio,m.frame,errors,bounds.x(),bounds.y(),bounds.width(),bounds.height());
                return false;
            }
            for(const auto &hit:labels)REQUIRE(layer.labelAt(m,hit.rect.center())==hit.frame);
            prev=m;
        }
        REQUIRE(layer.builds()==3);
    }
    puts("Scale pixel parity: 464 rendered frames and label hit tests at 100%, 125%, 150%, 200% passed");
    return true;
}
bool panTest(const Grid &g){
    QImage out(1920,30,QImage::Format_RGB32);
    RulerLayer layer;QPainter painter(&out);
    Projection previous;
    for(int i=0;i<840;++i) {
        Projection p{260,1660,double(i*3),2.,800.,270+i*3/2};
        if(i){
            const auto d=RulerLayer::damage(out.rect(),previous,p);
            REQUIRE(!d.all && d.region(out.rect()).boundingRect()==QRect(259,0,1661,30));
        }
        previous=p;
        layer.paint(painter,out.rect(),p,g,1);
        const auto &bar=g.score->bars.at(9);
        const int x=qRound(p.x(g.frameAt(bar.seconds)));
        if(x>260 && x<1890 && qAbs(x-800)>2){
            REQUIRE(layer.labelAt(p,{x+6,18})==g.nearest(bar.seconds));
            REQUIRE(qRed(out.pixel(x,3))==94);
        }
    }
    REQUIRE(layer.builds()<=4);
    printf("Scroll 840 frames, %llu scale builds\n",layer.builds());
    return true;
}
} // namespace

int main(int argc,char **argv){
    if(!qEnvironmentVariableIsSet("QT_QPA_FONTDIR"))
        qputenv("QT_QPA_FONTDIR",qgetenv("WINDIR")+"/Fonts");
    QApplication app(argc,argv);
    if(QFontDatabase().families().contains("Segoe UI"))app.setFont(QFont("Segoe UI",10));
    const Score score=example();
    const Grid grid{&score,60,25.0};
    return checkPixels(grid) && panTest(grid)?0:1;
}
