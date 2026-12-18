#include "widgets.h"
#include <QApplication>
#include <QButtonGroup>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QToolTip>
#include <QTreeWidget>

namespace tempoaxis {
namespace {
class ScoreTab final:public QAbstractButton {
public:
    explicit ScoreTab(QWidget *p):QAbstractButton(p) {
        setObjectName("TempoAxisScoreTab");
        setText(QStringLiteral("乐谱"));
        setCheckable(true);
        setFocusPolicy(Qt::NoFocus);
        setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Expanding);
        setMinimumWidth(48);
    }
    QSize sizeHint() const override {return QSize(64,44);}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const QColor fg=isChecked()||underMouse()?QColor(249,249,249):QColor(169,169,171);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(width()/2.0-11,1.5);
        p.setPen(QPen(fg,1.25,Qt::SolidLine,Qt::RoundCap));
        for (int i=0;i<4;++i)p.drawLine(QPointF(.5,4+i*3),QPointF(20.5,4+i*3));
        p.setPen(Qt::NoPen);
        p.setBrush(fg);
        p.drawEllipse(QPointF(6.5,15.2),3.1,2.25);
        p.drawRect(QRectF(8,6,1.6,9.2));
        p.drawEllipse(QPointF(14,12.3),3.1,2.25);
        p.drawRect(QRectF(15.5,4,1.6,8.4));
        p.drawPolygon(QPolygonF({QPointF(8,5.8),QPointF(17.1,3),QPointF(17.1,6.7),QPointF(8,9.5)}));
        p.restore();
        p.setPen(fg);
        p.drawText(QRect(0,height()-21,width(),17),Qt::AlignCenter,text());
        if(isChecked()) p.fillRect(0,height()-2,width(),2,QColor(230,67,53));
    }
};

class ModeSwitch final:public QAbstractButton{
public:
    explicit ModeSwitch(QWidget *p):QAbstractButton(p){
        setObjectName("TempoAxisMode"); setCheckable(true);
        setText(QStringLiteral("启用乐谱模式"));
        setFocusPolicy(Qt::StrongFocus);
    }
    QSize sizeHint()const override {return QSize(fontMetrics().horizontalAdvance(text())+45,28);}
    void paintEvent(QPaintEvent *)override{
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const int y=height()/2;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(22,22,24));
        p.drawRoundedRect(QRectF(0,y-6,24,12),6,6);
        p.setBrush(!isEnabled()?QColor(63,63,66):isChecked()?QColor(230,70,54):QColor(119,119,122));
        p.drawEllipse(QPointF(isChecked()?18:6,y),4.4,4.4);
        p.setPen(!isEnabled()?QColor(126,126,130):underMouse()||hasFocus()?Qt::white:QColor(220,220,222));
        p.drawText(rect().adjusted(33,0,0,0),Qt::AlignVCenter|Qt::AlignLeft,text());
    }
};

QPushButton *button(QWidget *parent,const char *id,const QString &caption) {
    auto *b=new QPushButton(caption,parent);b->setObjectName(id);
    b->setAutoDefault(false);b->setMinimumHeight(24);b->setFocusPolicy(Qt::TabFocus);
    return b;
}
// The host expects its button group to always have a current selection.
// Only mute that selection visually while the score page has the focus.
class NativeTabShade final:public QWidget {
public:
    explicit NativeTabShade(QWidget *p):QWidget(p) {
        setAttribute(Qt::WA_TransparentForMouseEvents);setFocusPolicy(Qt::NoFocus);
        setObjectName("TempoAxisInactiveTab");
    }
    void paintEvent(QPaintEvent *)override{
        QPainter p(this);
        p.fillRect(rect(),QColor(32,32,37,113));
        p.fillRect(0,height()-3,width(),3,QColor(33,33,38));
    }
};
}

BarEdit::BarEdit(QWidget *p):QLineEdit(p)
{
    setObjectName("TempoAxisBarEdit");
    setAccessibleName(QStringLiteral("小节与拍"));
    setToolTip(QStringLiteral("暂停后输入小节号，按回车跳转\n12.3 表示第 12 小节第 3 拍，12#2 表示第二遍"));
    setMaxLength(16);
    setFocusPolicy(Qt::ClickFocus);
    setAttribute(Qt::WA_Hover);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAlignment(Qt::AlignCenter);
    setTextMargins(0,0,0,0);
    display(-1,0);
    place(260,30,1.);
}
void BarEdit::place(int left,int height,double unit){
    const int pixels=qMax(1,qRound(18*unit));
    if(pixelHeight!=pixels){
        pixelHeight=pixels;
        setStyleSheet(QStringLiteral("QLineEdit#TempoAxisBarEdit{color:#cfcfd1;background-color:#212126;"
            "border:1px solid transparent;border-radius:2px;padding:0px;margin:0px;"
            "font-size:%1px;font-weight:600;min-width:0px;min-height:0px;max-height:256px;"
            "selection-background-color:#824139;selection-color:white;}"
            "QLineEdit#TempoAxisBarEdit:hover{background-color:#29292e;}"
            "QLineEdit#TempoAxisBarEdit:focus{color:#efefef;background-color:#1f1f1f;border-color:#e55346;}").arg(pixels));
    }
    // Align to the native clock column, independent of the toolbar and screen DPI.
    const int w=qMax(0,qMin(left-4,qRound(154*unit)));
    const int h=qMax(0,qMin(height-2,qRound(26*unit)));
    setGeometry(qMax(0,(left-w)/2),qMax(0,(height-h)/2),w,h);
}
void BarEdit::display(int n,int beat) {
    if(currentNumber==n && currentBeat==beat)return;
    currentNumber=n;currentBeat=beat;
    current=n>=0?QStringLiteral("%1丨%2").arg(n,3,10,QChar('0')).arg(beat,2,10,QChar('0'))
                :QStringLiteral("—丨—");
    // A paused edit can hold a draft. Playback always shows the live clock.
    if((isReadOnly() || !hasFocus()) && text()!=current){setText(current);update();}
}
void BarEdit::setPlaybackLocked(bool locked){
    if(isReadOnly()==locked)return;
    setReadOnly(locked);
    setFocusPolicy(locked?Qt::NoFocus:Qt::ClickFocus);
    setCursor(locked?Qt::ArrowCursor:Qt::IBeamCursor);
    if(locked){
        clearFocus();
        if(text()!=current)setText(current);
        deselect();
    }
    update();
}
void BarEdit::activateEditor(){
    if(refreshTransport)refreshTransport();
    if(isReadOnly())return;
    setFocus(Qt::MouseFocusReason);
    if(hasFocus() && !isReadOnly())selectAll();
}
void BarEdit::invalid(const QString &message){
    if(isReadOnly())return;
    setFocus(Qt::OtherFocusReason);selectAll();
    QToolTip::showText(mapToGlobal(QPoint(0,height()+1)),message,this);
}
void BarEdit::paintEvent(QPaintEvent *e){
    // The same QLineEdit owns the text in both states. Avoid running a
    // full styled text editor paint (margins, cursor, selection, IME) for a
    // passive clock. Keep keyboard editing and accessibility native.
    QPainter p(this);
    p.fillRect(rect(),underMouse()?QColor(41,41,46):QColor(33,33,38));
    if(hasFocus() && !isReadOnly()){
        p.end();QLineEdit::paintEvent(e);return;
    }
    p.setPen(QColor(207,207,209));
    p.drawText(rect(),Qt::AlignCenter|Qt::TextSingleLine,current);
}
bool BarEdit::event(QEvent *ev){
    // Resolve can block the native buttons' signals during a keyboard shortcut.
    // Check the current state again before Qt can give focus or select text.
    switch(ev->type()){
    case QEvent::FocusIn:
    case QEvent::MouseButtonPress:case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease:case QEvent::ContextMenu:
    case QEvent::DragEnter:case QEvent::DragMove:case QEvent::Drop:
    case QEvent::InputMethod:case QEvent::KeyPress:case QEvent::ShortcutOverride:
        if(refreshTransport)refreshTransport();
        if(isReadOnly()){
            if(ev->type()==QEvent::FocusIn)clearFocus();
            if(ev->type()==QEvent::ShortcutOverride || ev->type()==QEvent::DragEnter ||
               ev->type()==QEvent::DragMove || ev->type()==QEvent::Drop)ev->ignore();
            else ev->accept();
            return true;
        }
        break;
    case QEvent::MouseMove:
        if(isReadOnly()){ev->accept();return true;}
        break;
    default:break;
    }
    if(ev->type()==QEvent::ShortcutOverride) {
        auto *k=static_cast<QKeyEvent*>(ev);
        if(k->key()!=Qt::Key_Tab && k->key()!=Qt::Key_Backtab){ev->accept();return true;}
    }
    return QLineEdit::event(ev);
}
void BarEdit::mousePressEvent(QMouseEvent *e){
    const bool all=hasSelectedText() || !hasFocus();
    if(!hasFocus() && e->button()==Qt::LeftButton)setFocus(Qt::MouseFocusReason);
    QLineEdit::mousePressEvent(e);
    if(all && e->button()==Qt::LeftButton)selectAll();
}
void BarEdit::focusInEvent(QFocusEvent *e) {
    QLineEdit::focusInEvent(e);selectAll();update();
}
void BarEdit::focusOutEvent(QFocusEvent *e){
    QLineEdit::focusOutEvent(e);setText(current);deselect();update();
}
void BarEdit::keyPressEvent(QKeyEvent *e){
    if(e->key()==Qt::Key_Return||e->key()==Qt::Key_Enter){
        e->accept();if(!e->isAutoRepeat() && submit)submit(text());return;
    }
    if(e->key()==Qt::Key_Escape){e->accept();clearFocus();return;}
    QLineEdit::keyPressEvent(e);
}

Inspector::Inspector(QWidget *tabs,QStackedWidget *stack,QObject *p)
    :QObject(p),pages(stack),row(tabs)
{
    auto *layout=qobject_cast<QBoxLayout *>(tabs->layout());
    auto *file=tabs->findChild<QAbstractButton *>("btnFile",Qt::FindDirectChildrenOnly);
    if(!layout||!file||layout->indexOf(file)<0)return;
    for(int i=0;i<layout->count();++i) {
        auto *b=qobject_cast<QAbstractButton *>(layout->itemAt(i)->widget());
        if(!b)continue;
        oldTabs.push_back({b,b->minimumWidth(),b->sizePolicy()});
        b->setMinimumWidth(qMin(b->minimumWidth(),48));
        b->installEventFilter(this);
        connect(b,&QAbstractButton::clicked,this,[this](){if(active())select(false);});
        connect(b,&QAbstractButton::toggled,this,[this](bool checked){
            if(checked && active())alignPage();
        });
    }
    tab=new ScoreTab(tabs);
    tab->setFont(file->font());
    layout->insertWidget(layout->indexOf(file)+1,tab);
    tab->show();
    buildPage();
    // Do not change Resolve's page indices, checked buttons or active panel.
    // The score content is a real child of its Inspector with the exact
    // content rectangle. Native pages can keep updating behind it.
    page->hide();
    pages->installEventFilter(this);
    connect(tab,&QAbstractButton::clicked,this,[this](){select(true);});
    connect(pages,&QStackedWidget::currentChanged,this,[this](int){
        if(active())QTimer::singleShot(0,this,[this](){alignPage();});
    });
}
Inspector::~Inspector(){
    if(pages)pages->removeEventFilter(this);
    for(auto &n:oldTabs)if(n.button)n.button->removeEventFilter(this);
    delete shade.data();
    delete page.data();
    delete tab.data();
    for (auto &n:oldTabs) if(n.button)n.button->setMinimumWidth(n.minimum);
}
bool Inspector::active()const {return tab && tab->isChecked();}
bool Inspector::intact()const {return tab && pages && page && row;}
void Inspector::alignPage() {
    if(!intact()||!active())return;
    page->setGeometry(pages->geometry());
    if(pages->isVisible() && row->isVisible()) {page->show();page->raise();}
    else page->hide();
    for(auto &n:oldTabs) {
        if(!n.button || !n.button->isChecked())continue;
        if(!shade || shade->parentWidget()!=n.button) {
            delete shade.data();shade=new NativeTabShade(n.button);
        }
        shade->setGeometry(n.button->rect());
        shade->show();shade->raise();break;
    }
}
void Inspector::showScorePage(){
    if(!intact())return;
    tab->setChecked(true);alignPage();
}
void Inspector::select(bool on) {
    if(!intact())return;
    if(on){showScorePage();return;}
    tab->setChecked(false);
    page->hide();
    if(shade)shade->hide();
}
void Inspector::cancelSectionPress(){pressedSection=QModelIndex();pressedFrame=-1;}
bool Inspector::eventFilter(QObject *target,QEvent *ev){
    if(target==sectionViewport){
        // Qt normally selects the row on press, before itemClicked fires.
        // Keep selection tied to the playhead. Only a complete, stationary
        // left click on the same row can issue a seek. Hover and scroll stay live.
        const auto type=ev->type();
        if(type==QEvent::Hide || type==QEvent::WindowDeactivate)cancelSectionPress();
        if(type==QEvent::MouseMove && static_cast<QMouseEvent*>(ev)->buttons()!=Qt::NoButton){
            ev->accept();return true;
        }
        if(type!=QEvent::MouseButtonPress && type!=QEvent::MouseButtonDblClick &&
           type!=QEvent::MouseButtonRelease)return false;
        auto *mouse=static_cast<QMouseEvent*>(ev);
        const auto prior=pressedSection;
        const auto frame=pressedFrame;
        cancelSectionPress();
        ev->accept();
        if(type==QEvent::MouseButtonDblClick || mouse->button()!=Qt::LeftButton ||
           !active() || !sections->isEnabled() || !sectionPosition)return true;
        const auto stoppedAt=sectionPosition();
        if(stoppedAt<0)return true;
        const auto hit=sections->indexAt(mouse->pos());
        if(!hit.isValid())return true;
        if(type==QEvent::MouseButtonPress){pressedSection=hit;pressedFrame=stoppedAt;}
        else if(stoppedAt==frame && prior.isValid() && prior.row()==hit.row() && seekMark)seekMark(hit.row());
        return true;
    }
    if(!active())return false;
    if(target==pages){
        if(ev->type()==QEvent::Resize || ev->type()==QEvent::Move ||
           ev->type()==QEvent::Show || ev->type()==QEvent::Hide)
            alignPage();
    } else if(ev->type()==QEvent::MouseButtonPress &&
       static_cast<QMouseEvent*>(ev)->button()==Qt::LeftButton) {
        auto *b=qobject_cast<QAbstractButton *>(target);
        if(b&&b->isEnabled())select(false);
    } else if(ev->type()==QEvent::Resize && shade && shade->parent()==target)
        shade->setGeometry(shade->parentWidget()->rect());
    return false;
}
void Inspector::buildPage(){
    page=new QScrollArea(pages->parentWidget());
    page->setObjectName("TempoAxisPage");
    page->setFrameShape(QFrame::NoFrame);
    page->setWidgetResizable(true);
    page->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body=new QWidget;
    body->setObjectName("TempoAxisBody");
    page->setWidget(body);
    body->setStyleSheet(R"(
      QWidget#TempoAxisBody { background:#28282e; color:#d6d6d9; }
      QWidget#TempoAxisBody QLabel {background:transparent; color:#c9c9cc; font-size:12px; border:none;}
      QWidget#TempoAxisBody QLabel#TempoAxisFile {font-size:13px; color:#f0f0f0; font-weight:600;}
      QWidget#TempoAxisBody QLabel#TempoAxisStats {font-size:11px; color:#a7a7ab;}
      QWidget#TempoAxisBody QPushButton { background:#3c3d42;color:#ececee;border:1px solid #17171a;
          border-radius:4px;font-size:12px;padding:2px 12px;min-height:18px;}
      QWidget#TempoAxisBody QPushButton:hover {background:#4b4c51;}
      QWidget#TempoAxisBody QPushButton:pressed {background:#1c1c20;}
      QWidget#TempoAxisBody QPushButton:disabled {color:#78797d;background:#303036;border-color:#222226;}
      QWidget#TempoAxisBody QDoubleSpinBox {background:#202020;color:#ededed;
          border:1px solid #0b0b0c;border-radius:2px;min-height:20px;padding:0 5px;font-size:12px;}
      QWidget#TempoAxisBody QDoubleSpinBox:focus {border:1px solid #cf4b40;}
      QTreeWidget#TempoAxisSections { background:#222227; alternate-background-color:#25252a;
          color:#cfcfd2; border:1px solid #18181b;outline:none; font-size:12px; }
      QTreeWidget#TempoAxisSections::item {padding:3px 8px;min-height:16px;border:none;}
      QTreeWidget#TempoAxisSections::item:selected {background:#44454a;color:#fff;}
      QTreeWidget#TempoAxisSections::item:hover {background:#38393e;}
      QTreeWidget#TempoAxisSections QHeaderView::section {background:#2f3035;color:#aaaab0;
          padding:3px 8px;border:none;border-bottom:1px solid #19191c;font-size:11px;}
    )");
    auto *v=new QVBoxLayout(body);v->setContentsMargins(15,11,15,12);v->setSpacing(8);
    auto *first=new QHBoxLayout;
    mode=new ModeSwitch(body);
    browse=button(body,"TempoAxisImport",QStringLiteral("导入 MSCZ 文件"));
    first->addWidget(mode);first->addStretch(1);first->addWidget(browse);v->addLayout(first);
    auto *line=new QFrame(body);line->setFixedHeight(1);line->setStyleSheet("background:#151517;");v->addWidget(line);
    auto *title=new QHBoxLayout;
    filename=new QLabel(body);filename->setObjectName("TempoAxisFile");
    filename->setTextFormat(Qt::PlainText);filename->setMinimumWidth(50);
    filename->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    stats=new QLabel(body);stats->setObjectName("TempoAxisStats");
    title->addWidget(filename,1);title->addWidget(stats);v->addLayout(title);
    auto *a=new QHBoxLayout;
    auto *offsetLabel=new QLabel(QStringLiteral("首拍偏移"),body);a->addWidget(offsetLabel);
    offset=new QDoubleSpinBox(body);offset->setObjectName("TempoAxisOffset");
    offsetLabel->setBuddy(offset);offset->setAccessibleName(offsetLabel->text());
    offset->setDecimals(1); offset->setRange(-86400000,86400000);offset->setSingleStep(1);
    offset->setButtonSymbols(QAbstractSpinBox::NoButtons);offset->setSuffix(" ms");
    offset->setAlignment(Qt::AlignRight);offset->setKeyboardTracking(false);
    offset->setToolTip(QStringLiteral("相对时间线起点，正数表示音乐稍后开始。双击数值可编辑。"));
    a->addStretch(1);a->addWidget(offset);offset->setFixedWidth(128);
    anchor=button(body,"TempoAxisAlign",QStringLiteral("对齐播放头"));
    anchor->setToolTip(QStringLiteral("把乐谱第一个小节的首拍对齐到当前播放头。"));
    a->addSpacing(4);a->addWidget(anchor);v->addLayout(a);
    auto *marks=new QHBoxLayout;
    add=button(body,"TempoAxisAdd",QStringLiteral("添加段落标记"));
    clear=button(body,"TempoAxisClear",QStringLiteral("清除段落标记"));
    clear->setToolTip(QStringLiteral("只清除本插件在当前时间线添加的段落标记。"));
    marks->addWidget(add,1);marks->addWidget(clear,1);v->addLayout(marks);
    feedback=new QLabel(body);feedback->setObjectName("TempoAxisStatus");feedback->setTextFormat(Qt::PlainText);
    feedback->setWordWrap(true);feedback->setMinimumHeight(18);
    v->addWidget(feedback);
    sections=new QTreeWidget(body);sections->setObjectName("TempoAxisSections");
    sections->setMouseTracking(true);
    sectionViewport=sections->viewport();
    sectionViewport->setAttribute(Qt::WA_Hover);
    sectionViewport->installEventFilter(this);
    sections->setColumnCount(3);
    sections->setHeaderLabels({QStringLiteral("段落"),QStringLiteral("小节"),QStringLiteral("时间码")});
    sections->setAlternatingRowColors(true);sections->setRootIsDecorated(false);
    sections->setUniformRowHeights(true);sections->setIndentation(0);
    sections->setFocusPolicy(Qt::NoFocus);sections->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sections->header()->setDefaultAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    sections->header()->setStretchLastSection(false);
    sections->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    sections->header()->resizeSection(1,74);sections->header()->resizeSection(2,119);
    sections->setMinimumHeight(47);
    sections->setToolTip(QStringLiteral("暂停后单击段落跳转。播放中仅显示悬浮高亮。"));
    v->addWidget(sections,1);
    emptyFill=new QWidget(body);v->addWidget(emptyFill,1);
    connect(mode,&QAbstractButton::clicked,this,[this](bool b){if(toggle)toggle(b);});
    connect(browse,&QPushButton::clicked,this,[this](){if(import)import();});
    connect(anchor,&QPushButton::clicked,this,[this](){if(align)align();});
    connect(add,&QPushButton::clicked,this,[this](){if(addMarkers)addMarkers();});
    connect(clear,&QPushButton::clicked,this,[this](){if(clearMarkers)clearMarkers();});
    connect(offset,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value){if(changeOffset)changeOffset(value);});
    setScore(nullptr,{},Timeline{},0);state(false,false,false,false,false);
    status(QStringLiteral("正在连接当前时间线…"));
}
void Inspector::setOffset(double v) {
    if(!page)return;
    const QSignalBlocker quiet(offset);offset->setValue(v);
}
void Inspector::setScore(const Score *s,const QString &path,const Timeline &t,double ms) {
    if(!page)return;
    cancelSectionPress();
    setOffset(ms);
    auto label=s?QFileInfo(path).fileName():QStringLiteral("未导入乐谱");
    filename->setText(filename->fontMetrics().elidedText(label,Qt::ElideMiddle,qMax(125,row?row->width()-183:215)));
    filename->setToolTip(path);
    stats->setText(s?QStringLiteral("%1 小节  ·  %2 段  ·  %3 fps").arg(s->bars.size()).arg(s->marks.size()).arg(t.rate.fps,0,'g',5):QString());
    sections->clear();selection=-1;
    if(s){
        const Grid grid{s,t.rate.fps,ms};
        for(const auto &m:s->marks){
            const auto frame=grid.nearest(m.seconds);
            const auto time=frame<0||frame>=t.frames?QStringLiteral("超出范围"):t.code(frame);
            auto *it=new QTreeWidgetItem(sections,QStringList{m.name,QString::number(m.bar),time});
            it->setToolTip(0,m.name+QStringLiteral("  ·  第 %1 小节").arg(m.bar));
        }
    }
    sections->setVisible(s&&!s->marks.isEmpty());
    emptyFill->setVisible(!s||s->marks.isEmpty());
}
void Inspector::state(bool online,bool hasScore,bool enabled,bool loading,bool writing){
    if(!page)return;
    const bool ready=online&&hasScore&&!loading&&!writing;
    mode->setChecked(enabled);mode->setEnabled(online&&!loading&&!writing);
    browse->setEnabled(online&&!loading&&!writing);
    offset->setEnabled(ready);anchor->setEnabled(ready);
    add->setEnabled(ready&&enabled&&sections->topLevelItemCount());
    clear->setEnabled(online&&!loading&&!writing);
    if(!ready || !enabled)cancelSectionPress();
    sections->setEnabled(ready&&enabled);
}
void Inspector::highlight(int index) {
    if(!page||selection==index)return;
    selection=index;
    sections->setCurrentItem(sections->topLevelItem(index));
}
void Inspector::status(const QString &text,bool warning){
    if(!page)return;
    feedback->setText(text);feedback->setToolTip(text);
    feedback->setStyleSheet(warning?"QLabel#TempoAxisStatus{color:#f0b680;font-size:11px;}":
                                    "QLabel#TempoAxisStatus{color:#adadb2;font-size:11px;}");
}
} // namespace tempoaxis
