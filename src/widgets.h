#pragma once
#include "timebase.h"
#include <QAbstractButton>
#include <QLineEdit>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QScrollArea>
#include <QVector>
#include <functional>
class QLabel;
class QStackedWidget;
class QDoubleSpinBox;
class QPushButton;
class QTreeWidget;
class QToolButton;

namespace tempoaxis {

class BarEdit final : public QLineEdit {
public:
    explicit BarEdit(QWidget *parent);
    void place(int left,int height,double unit);
    void display(int number,int beat);
    void setPlaybackLocked(bool locked);
    void activateEditor();
    void invalid(const QString &message);
    std::function<void()> refreshTransport;
    std::function<void(QString)> submit;
    bool event(QEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void focusInEvent(QFocusEvent *) override;
    void focusOutEvent(QFocusEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
private:
    QString current;
    int currentNumber=-1,currentBeat=-1,pixelHeight=0;
};

class Inspector final : public QObject {
public:
    Inspector(QWidget *tabRow, QStackedWidget *stack, QObject *parent);
    ~Inspector() override;
    void select(bool on);
    bool active() const;
    bool intact() const;
    void status(const QString &text, bool warning=false);
    void setScore(const Score *s, const QString &path, const Timeline &t, double offset);
    void state(bool online,bool hasScore,bool enabled,bool loading,bool writing);
    void highlight(int index);
    void cancelSectionPress();
    void setOffset(double value);
    std::function<void()> import,align,addMarkers,clearMarkers;
    std::function<void(double)> changeOffset;
    std::function<void(bool)> toggle;
    std::function<qint64()> sectionPosition;
    std::function<void(int)> seekMark;
protected:
    bool eventFilter(QObject *,QEvent *) override;
private:
    struct NativeTab { QPointer<QAbstractButton> button; int minimum; QSizePolicy policy; };
    QVector<NativeTab> oldTabs;
    QPointer<QAbstractButton> tab;
    QPointer<QWidget> shade,emptyFill;
    QPointer<QStackedWidget> pages;
    QPointer<QScrollArea> page;
    QPointer<QWidget> row;
    QAbstractButton *mode=nullptr;
    QPushButton *browse=nullptr,*add=nullptr,*clear=nullptr,*anchor=nullptr;
    QLabel *filename=nullptr,*stats=nullptr,*feedback=nullptr;
    QDoubleSpinBox *offset=nullptr;
    QTreeWidget *sections=nullptr;
    QPointer<QWidget> sectionViewport;
    QPersistentModelIndex pressedSection;
    qint64 pressedFrame=-1;
    int selection=-1;
    void buildPage();
    void alignPage();
    void showScorePage();
};
} // namespace tempoaxis
