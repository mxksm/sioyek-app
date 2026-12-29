#pragma once
#include <QWidget>
#include <QCursor>
#include <QPolygonF>
#include <QTransform>
#include "book.h"
class MainWidget;
class QKeyEvent;
class InkLasso : public QWidget {
    MainWidget* pane_;
    QPolygonF polygon_;
    std::vector<InkSelectionItem> selected_;
    QRectF bounds_;
    QPointF start_, anchor_;
    bool awaiting_register_ = false;
    char register_ = '"';
    void changed();
    QTransform transform_;
    enum class Drag { None, Select, Move, Scale } drag_ = Drag::None;
    QPointF window_point(QPointF point) const;
    void update_bounds();
public:
    explicit InkLasso(MainWidget* pane);
    void press(QPointF point);
    void move(QPointF point);
    void release(QPointF point);
    void clear();
    bool yank(bool cut = false, char reg = '"');
    static void paste_image(MainWidget* pane, QPoint globalPointer = QCursor::pos());
    bool insert(QPointF center, std::vector<FreehandDrawing> strokes);
    static void paste_at_center(MainWidget* pane, char reg = '"');
    bool paste(QPointF center, char reg = '"');
    bool handle_key(QKeyEvent* event);
    bool cancel_drag();
    void paintEvent(QPaintEvent*) override;
    void recolor(char color);
    bool has_selection() const { return !selected_.empty(); }
};
