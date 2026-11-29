#pragma once
#include <QFrame>
#include <QListWidget>
#include <QLabel>
#include <QVBoxLayout>

class RecentTabSwitcher : public QFrame {
public:
    QListWidget* list;
    QLabel* detail;
    explicit RecentTabSwitcher(QWidget* parent) : QFrame(parent) {
        setObjectName("recentTabSwitcher");
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        QFont text_font = font();
        text_font.setPointSize(12);
        setFont(text_font);
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(8);
        auto title = new QLabel("Recent tabs", this);
        QFont title_font = text_font;
        title_font.setBold(true);
        title->setFont(title_font);
        layout->addWidget(title);
        list = new QListWidget(this);
        list->setObjectName("recentTabList");
        list->setFocusPolicy(Qt::NoFocus);
        list->setFrameShape(QFrame::NoFrame);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        list->setTextElideMode(Qt::ElideMiddle);
        list->setSelectionMode(QAbstractItemView::SingleSelection);
        layout->addWidget(list, 1);
        detail = new QLabel(this);
        detail->setTextFormat(Qt::PlainText);
        detail->setMinimumWidth(0);
        layout->addWidget(detail);
    }
    int preferred_height(int rows) const {
        // Size the list to its rows instead of stretching it into a fixed
        // allowance for the header/footer, which leaves empty space below it.
        const auto margins = layout()->contentsMargins();
        return 2 * frameWidth() + margins.top() + margins.bottom()
            + 2 * layout()->spacing() + layout()->itemAt(0)->sizeHint().height()
            + detail->sizeHint().height() + rows * 36;
    }
};
