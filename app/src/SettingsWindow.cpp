#include "App/SettingsWindow.hpp"

#include "App/ActionItems.hpp"
#include "App/Theme.hpp"

#include <QAbstractItemModel>
#include <QCursor>
#include <QDir>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QMetaObject>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSplitter>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

using namespace Application;

namespace
{
    struct LaunchPresetOption
    {
        const char *id;
        const char *label;
        const char *target;
    };

    constexpr LaunchPresetOption kLaunchPresetOptions[] = {
        {"browser", "Default Browser", "https://www.google.com"},
        {"explorer", "File Explorer", "explorer.exe"},
        {"calculator", "Calculator", "calc.exe"},
        {"notepad", "Notepad", "notepad.exe"},
        {"paint", "Paint", "mspaint.exe"},
        {"taskmgr", "Task Manager", "taskmgr.exe"},
        {"custom", "Custom App...", ""}};

    int modifierMask(bool ctrl, bool alt, bool shift, bool win)
    {
        int mask = 0;
        if (ctrl)
            mask |= 0x0002;
        if (alt)
            mask |= 0x0001;
        if (shift)
            mask |= 0x0004;
        if (win)
            mask |= 0x0008;
        return mask;
    }

    void fillKeystrokeKeyCombo(QComboBox *combo, const std::function<QString(int)> &keyDisplayName)
    {
        if (combo == nullptr)
        {
            return;
        }

        combo->clear();
        for (int key = 'A'; key <= 'Z'; ++key)
        {
            combo->addItem(QString(QChar(key)), key);
        }
        for (int key = '0'; key <= '9'; ++key)
        {
            combo->addItem(QString(QChar(key)), key);
        }

        const std::vector<int> navKeys = {
            0x0D, 0x09, 0x1B, 0x20, 0x08, 0x2E, 0x2D, 0x25, 0x26, 0x27, 0x28,
            0x24, 0x23, 0x21, 0x22, 0x14, 0x90, 0x91, 0x2C, 0x13, 0x5D,
        };
        for (int key : navKeys)
        {
            combo->addItem(keyDisplayName(key), key);
        }

        for (int key = 0x70; key <= 0x87; ++key)
        {
            combo->addItem(keyDisplayName(key), key);
        }

        const std::vector<int> symbolKeys = {
            0xBD, 0xBB, 0xBA, 0xDE, 0xBC, 0xBE, 0xBF, 0xC0, 0xDB, 0xDD, 0xDC,
        };
        for (int key : symbolKeys)
        {
            combo->addItem(keyDisplayName(key), key);
        }

        for (int key = 0x60; key <= 0x69; ++key)
        {
            combo->addItem(keyDisplayName(key), key);
        }
        const std::vector<int> numpadOps = {0x6A, 0x6B, 0x6D, 0x6E, 0x6F};
        for (int key : numpadOps)
        {
            combo->addItem(keyDisplayName(key), key);
        }

        const std::vector<int> mediaKeys = {
            0xB3, 0xB0, 0xB1, 0xB2, 0xAF, 0xAE, 0xAD, 0xB5,
        };
        for (int key : mediaKeys)
        {
            combo->addItem(QString("Media: %1").arg(keyDisplayName(key)), key);
        }

        const std::vector<int> browserKeys = {
            0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xB4, 0xB6, 0xB7,
        };
        for (int key : browserKeys)
        {
            combo->addItem(keyDisplayName(key), key);
        }
    }

    void clearLayoutWidgets(QLayout *layout)
    {
        if (layout == nullptr)
        {
            return;
        }
        while (QLayoutItem *item = layout->takeAt(0))
        {
            if (QWidget *widget = item->widget())
            {
                widget->deleteLater();
            }
            delete item;
        }
    }

    void setCancelChannelRowVisible(QFormLayout *form, QSpinBox *channelSpin, CancelLevel level)
    {
        const bool needsChannel =
            level == CancelLevel::MostRecent || level == CancelLevel::Channel;
        channelSpin->setVisible(needsChannel);
        if (form != nullptr)
        {
            if (QWidget *label = form->labelForField(channelSpin))
            {
                label->setVisible(needsChannel);
            }
        }
    }

    QString cancelHelpForLevel(CancelLevel level)
    {
        if (level == CancelLevel::MostRecent)
        {
            return QStringLiteral(
                "Cancels the most recently submitted action on the chosen channel. "
                "Use channel 0 for the most recent action on any channel. "
                "Never cancels the action that contains this item.");
        }
        if (level == CancelLevel::Channel)
        {
            return QStringLiteral("Cancels every cancelable action on the chosen channel.");
        }
        return QStringLiteral("Cancels every cancelable action.");
    }

    QString slugify(const QString &seed, const QString &prefix)
    {
        QString slug = seed.trimmed().toLower();
        for (int i = 0; i < slug.size(); ++i)
        {
            const QChar c = slug[i];
            if (c.isLetterOrNumber())
            {
                continue;
            }
            slug[i] = '-';
        }

        while (slug.contains("--"))
        {
            slug.replace("--", "-");
        }

        slug.remove(QRegularExpression("^-+"));
        slug.remove(QRegularExpression("-+$"));
        if (slug.isEmpty())
        {
            slug = prefix;
        }

        return prefix + "-" + slug;
    }

    /**
     * @brief Wraps editor content in a transparent, vertical-only scroll area.
     *
     * The editor pages own their styled background; the scroll area must stay
     * invisible so the rounded pane corners are not covered by an opaque
     * rectangle.
     */
    QScrollArea *wrapInScrollArea(QWidget *content, QWidget *parent, bool allowHorizontal = false)
    {
        auto *scroll = new QScrollArea(parent);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(
            allowHorizontal ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        scroll->setAutoFillBackground(false);
        scroll->viewport()->setAutoFillBackground(false);
        scroll->setWidget(content);
        // Must come after setWidget: QScrollArea::setWidget force-enables
        // autoFillBackground, which paints an opaque palette-colored (dark in
        // dark mode) rectangle behind the sections.
        content->setAutoFillBackground(false);
        return scroll;
    }

    /// @brief Keeps editor content at its natural size so a parent QScrollArea
    /// scrolls instead of squashing rows (widgetResizable would otherwise shrink
    /// the widget to the viewport and clip controls that do not fit).
    void lockScrollContentToHint(QWidget *content)
    {
        const auto apply = [content]()
        {
            if (content == nullptr)
            {
                return;
            }
            const QSize hint = content->sizeHint();
            if (hint.width() > 0)
            {
                content->setMinimumWidth(hint.width());
            }
            if (hint.height() > 0)
            {
                content->setMinimumHeight(hint.height());
            }
        };
        content->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Minimum);
        apply();
        QMetaObject::invokeMethod(content, apply, Qt::QueuedConnection);
    }

    /// @brief Stops QFormLayout from shrinking row labels so "Start angle" cannot
    /// become "Start angl" when the Global pane is narrow.
    void lockFormLabelsToFullText(QFormLayout *form)
    {
        if (form == nullptr)
        {
            return;
        }
        const auto apply = [form]()
        {
            if (form == nullptr)
            {
                return;
            }
            int maxLabelWidth = 0;
            for (int i = 0; i < form->rowCount(); ++i)
            {
                QLayoutItem *item = form->itemAt(i, QFormLayout::LabelRole);
                if (item == nullptr || item->widget() == nullptr)
                {
                    continue;
                }
                QWidget *widget = item->widget();
                widget->ensurePolished();
                widget->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
                int width = widget->sizeHint().width();
                if (auto *label = qobject_cast<QLabel *>(widget))
                {
                    label->setWordWrap(false);
                    width = std::max(width, label->fontMetrics().horizontalAdvance(label->text()) + 8);
                }
                widget->setMinimumWidth(width);
                maxLabelWidth = std::max(maxLabelWidth, width);
            }
            for (int i = 0; i < form->rowCount(); ++i)
            {
                QLayoutItem *item = form->itemAt(i, QFormLayout::LabelRole);
                if (item != nullptr && item->widget() != nullptr && maxLabelWidth > 0)
                {
                    item->widget()->setMinimumWidth(maxLabelWidth);
                }
            }
        };
        apply();
        if (QWidget *host = form->parentWidget())
        {
            QMetaObject::invokeMethod(host, apply, Qt::QueuedConnection);
        }
    }

    constexpr int kRiceSpinMinWidth = 92;

    void sizeRiceSpin(QWidget *spin)
    {
        spin->setMinimumWidth(kRiceSpinMinWidth);
        spin->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    }

    /// @brief Left-aligns rice spins so fraction/angle/% share one column.
    QWidget *riceControlRow(QWidget *parent, QWidget *primary, QWidget *toggle = nullptr,
                            QWidget *secondary = nullptr)
    {
        auto *row = new QWidget(parent);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(8);
        layout->addWidget(primary, 0, Qt::AlignVCenter);
        if (toggle != nullptr)
        {
            layout->addWidget(toggle, 0, Qt::AlignVCenter);
        }
        if (secondary != nullptr)
        {
            layout->addWidget(secondary, 0, Qt::AlignVCenter);
        }
        layout->addStretch(1);
        return row;
    }

    /// @brief Stacks rice spins so X/Y (or other pairs) stay visible in a narrow pane.
    QWidget *riceControlColumn(QWidget *parent, QWidget *first, QWidget *second)
    {
        auto *column = new QWidget(parent);
        auto *layout = new QVBoxLayout(column);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);
        layout->addWidget(first, 0, Qt::AlignLeft);
        layout->addWidget(second, 0, Qt::AlignLeft);
        return column;
    }

    struct ReorderableListRow
    {
        QWidget *widget{nullptr};
        QLabel *label{nullptr};
        QToolButton *moveUpButton{nullptr};
        QToolButton *moveDownButton{nullptr};
        QToolButton *openButton{nullptr};
        QToolButton *removeButton{nullptr};
    };

    void syncReorderableListRowSelection(QListWidget *list)
    {
        if (list == nullptr)
        {
            return;
        }
        const int current = list->currentRow();
        for (int row = 0; row < list->count(); ++row)
        {
            QListWidgetItem *item = list->item(row);
            QWidget *widget = item != nullptr ? list->itemWidget(item) : nullptr;
            if (widget == nullptr)
            {
                continue;
            }
            const bool selected = row == current;
            if (widget->property("selected").toBool() == selected)
            {
                continue;
            }
            widget->setProperty("selected", selected);
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
            widget->update();
        }
    }

    /// @brief Label + per-row Up/Down/Remove controls for slot and action-item lists.
    /// The row widget paints its own bar so text/controls stay inside it (QListWidget
    /// item chrome + setItemWidget padding often leaves labels outside the fill).
    /// When includeOpenButton is true (wheel slots), adds Open next to Remove.
    ReorderableListRow makeReorderableListRow(QWidget *parent, const QString &labelText,
                                              bool includeOpenButton = false)
    {
        ReorderableListRow row;
        row.widget = new QWidget(parent);
        row.widget->setObjectName(QStringLiteral("reorderableListRow"));
        row.widget->setAttribute(Qt::WA_StyledBackground, true);
        row.widget->setProperty("selected", false);
        auto *layout = new QHBoxLayout(row.widget);
        layout->setContentsMargins(14, 10, 10, 10);
        layout->setSpacing(6);
        layout->setAlignment(Qt::AlignVCenter);

        row.label = new QLabel(labelText, row.widget);
        row.label->setObjectName(QStringLiteral("reorderableListRowLabel"));
        row.label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
        row.label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        row.label->setWordWrap(false);
        row.label->setAttribute(Qt::WA_TransparentForMouseEvents, true);

        const auto makeRowButton = [&](Qt::ArrowType arrow, const QString &objectName,
                                       const QString &tooltip) -> QToolButton *
        {
            auto *button = new QToolButton(row.widget);
            button->setObjectName(objectName);
            button->setAutoRaise(true);
            button->setCursor(Qt::PointingHandCursor);
            button->setFocusPolicy(Qt::NoFocus);
            button->setFixedSize(28, 28);
            button->setToolTip(tooltip);
            if (arrow == Qt::NoArrow)
            {
                button->setText(QStringLiteral("×"));
                button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            }
            else
            {
                button->setArrowType(arrow);
                button->setToolButtonStyle(Qt::ToolButtonIconOnly);
            }
            return button;
        };

        row.moveUpButton = makeRowButton(Qt::UpArrow, QStringLiteral("listRowButton"),
                                         QStringLiteral("Move up"));
        row.moveDownButton = makeRowButton(Qt::DownArrow, QStringLiteral("listRowButton"),
                                           QStringLiteral("Move down"));
        if (includeOpenButton)
        {
            row.openButton = makeRowButton(Qt::RightArrow, QStringLiteral("listRowButton"),
                                           QStringLiteral("Open action"));
        }
        row.removeButton = makeRowButton(Qt::NoArrow, QStringLiteral("listRowRemoveButton"),
                                         QStringLiteral("Remove"));

        layout->addWidget(row.label, 1, Qt::AlignVCenter);
        layout->addWidget(row.moveUpButton, 0, Qt::AlignVCenter);
        layout->addWidget(row.moveDownButton, 0, Qt::AlignVCenter);
        if (row.openButton != nullptr)
        {
            layout->addWidget(row.openButton, 0, Qt::AlignVCenter);
        }
        layout->addWidget(row.removeButton, 0, Qt::AlignVCenter);

        const int rowHeight = std::max(48, row.widget->sizeHint().height());
        row.widget->setFixedHeight(rowHeight);
        return row;
    }

    struct ActionItemListRow
    {
        QWidget *widget{nullptr};
        QToolButton *expandToggle{nullptr};
        QLabel *label{nullptr};
        QToolButton *moveUpButton{nullptr};
        QToolButton *moveDownButton{nullptr};
        QToolButton *removeButton{nullptr};
        QWidget *detailHost{nullptr};
        QVBoxLayout *detailLayout{nullptr};
    };

    /// @brief QStackedWidget that sizes to the current page instead of the tallest.
    /// Plain QStackedLayout still mins/hints to the max of every page, which left
    /// random bottom padding after opening a taller item type then a shorter one.
    class ShrinkingStackedWidget final : public QStackedWidget
    {
    public:
        explicit ShrinkingStackedWidget(QWidget *parent = nullptr)
            : QStackedWidget(parent)
        {
            setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
            connect(this, &QStackedWidget::currentChanged, this, [this](int)
                    { shrinkToCurrentPage(); });
            connect(this, &QStackedWidget::widgetRemoved, this, [this](int)
                    { shrinkToCurrentPage(); });
        }

        QSize sizeHint() const override
        {
            if (QWidget *page = currentWidget())
            {
                return page->sizeHint();
            }
            return QSize(0, 0);
        }

        QSize minimumSizeHint() const override
        {
            if (QWidget *page = currentWidget())
            {
                return page->minimumSizeHint();
            }
            return QSize(0, 0);
        }

        void shrinkToCurrentPage()
        {
            const int current = currentIndex();
            for (int i = 0; i < count(); ++i)
            {
                QWidget *page = widget(i);
                if (page == nullptr)
                {
                    continue;
                }
                // Ignored pages drop out of QStackedLayout's max-size calculation.
                if (i == current)
                {
                    page->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
                    page->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
                }
                else
                {
                    page->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
                }
            }
            updateGeometry();
            if (QWidget *host = parentWidget())
            {
                host->updateGeometry();
            }
        }
    };

    /// @brief Expandable action-item row: header controls + inline detail host.
    /// Collapsed chrome matches wheel-slot rows (fixed header height, tight margins).
    ActionItemListRow makeActionItemListRow(QWidget *parent, const QString &labelText)
    {
        ActionItemListRow row;
        row.widget = new QWidget(parent);
        row.widget->setObjectName(QStringLiteral("reorderableListRow"));
        row.widget->setAttribute(Qt::WA_StyledBackground, true);
        row.widget->setProperty("selected", false);
        auto *outer = new QVBoxLayout(row.widget);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);

        auto *header = new QWidget(row.widget);
        header->setObjectName(QStringLiteral("actionItemRowHeader"));
        auto *headerLayout = new QHBoxLayout(header);
        // Match makeReorderableListRow so collapsed text/icons stay centered.
        headerLayout->setContentsMargins(14, 10, 10, 10);
        headerLayout->setSpacing(6);
        headerLayout->setAlignment(Qt::AlignVCenter);

        const auto makeRowButton = [&](Qt::ArrowType arrow, const QString &objectName,
                                       const QString &tooltip) -> QToolButton *
        {
            auto *button = new QToolButton(header);
            button->setObjectName(objectName);
            button->setAutoRaise(true);
            button->setCursor(Qt::PointingHandCursor);
            button->setFocusPolicy(Qt::NoFocus);
            button->setFixedSize(28, 28);
            button->setToolTip(tooltip);
            if (arrow == Qt::NoArrow)
            {
                button->setText(QStringLiteral("×"));
                button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            }
            else
            {
                button->setArrowType(arrow);
                button->setToolButtonStyle(Qt::ToolButtonIconOnly);
            }
            return button;
        };

        row.expandToggle = makeRowButton(Qt::RightArrow, QStringLiteral("listRowButton"),
                                         QStringLiteral("Show or hide item details"));
        row.expandToggle->setObjectName(QStringLiteral("actionItemExpandToggle"));
        row.expandToggle->setCheckable(true);
        row.expandToggle->setChecked(false);

        row.label = new QLabel(labelText, header);
        row.label->setObjectName(QStringLiteral("reorderableListRowLabel"));
        row.label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
        row.label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        row.label->setWordWrap(false);
        row.label->setAttribute(Qt::WA_TransparentForMouseEvents, true);

        row.moveUpButton = makeRowButton(Qt::UpArrow, QStringLiteral("listRowButton"),
                                         QStringLiteral("Move up"));
        row.moveDownButton = makeRowButton(Qt::DownArrow, QStringLiteral("listRowButton"),
                                           QStringLiteral("Move down"));
        row.removeButton = makeRowButton(Qt::NoArrow, QStringLiteral("listRowRemoveButton"),
                                         QStringLiteral("Remove"));

        headerLayout->addWidget(row.expandToggle, 0, Qt::AlignVCenter);
        headerLayout->addWidget(row.label, 1, Qt::AlignVCenter);
        headerLayout->addWidget(row.moveUpButton, 0, Qt::AlignVCenter);
        headerLayout->addWidget(row.moveDownButton, 0, Qt::AlignVCenter);
        headerLayout->addWidget(row.removeButton, 0, Qt::AlignVCenter);

        const int headerHeight = std::max(48, header->sizeHint().height());
        header->setFixedHeight(headerHeight);

        row.detailHost = new QWidget(row.widget);
        row.detailHost->setObjectName(QStringLiteral("actionItemDetailHost"));
        row.detailHost->setAttribute(Qt::WA_StyledBackground, true);
        row.detailHost->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
        row.detailLayout = new QVBoxLayout(row.detailHost);
        row.detailLayout->setContentsMargins(12, 6, 12, 8);
        row.detailLayout->setSpacing(0);
        row.detailLayout->setSizeConstraint(QLayout::SetMinimumSize);
        row.detailHost->hide();

        outer->addWidget(header, 0);
        outer->addWidget(row.detailHost, 0);
        outer->setSizeConstraint(QLayout::SetMinimumSize);
        row.widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
        row.widget->setMinimumHeight(headerHeight);
        return row;
    }

    /// @brief Viewport overlay that draws the drop line above opaque row widgets.
    class DropIndicatorOverlay final : public QWidget
    {
    public:
        explicit DropIndicatorOverlay(QWidget *parent)
            : QWidget(parent)
        {
            setAttribute(Qt::WA_TransparentForMouseEvents);
            setAttribute(Qt::WA_NoSystemBackground);
            setAttribute(Qt::WA_TranslucentBackground);
            hide();
        }

        void setIndicatorY(int y)
        {
            if (m_y == y)
            {
                return;
            }
            m_y = y;
            update();
        }

        void clearIndicator()
        {
            setIndicatorY(-1);
            hide();
        }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            if (m_y < 0)
            {
                return;
            }

            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing, true);

            const QColor lineColor(14, 99, 156); // matches settings accent (#0e639c)
            const int left = 10;
            const int right = std::max(left + 8, width() - 10);
            const int y = m_y;

            painter.setPen(QPen(lineColor, 3, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(left + 6, y, right - 6, y);

            painter.setBrush(lineColor);
            painter.setPen(Qt::NoPen);
            painter.drawEllipse(QPointF(left + 3, y), 5.0, 5.0);
            painter.drawEllipse(QPointF(right - 3, y), 5.0, 5.0);
        }

    private:
        int m_y{-1};
    };

    /// @brief QListWidget with InternalMove reorder and a visible drop indicator overlay.
    class ReorderListWidget final : public QListWidget
    {
    public:
        explicit ReorderListWidget(QWidget *parent = nullptr)
            : QListWidget(parent)
        {
            setDragEnabled(true);
            setAcceptDrops(true);
            setDropIndicatorShown(false); // built-in line sits under row widgets
            setDefaultDropAction(Qt::MoveAction);
            setDragDropMode(QAbstractItemView::InternalMove);
            setSelectionMode(QAbstractItemView::SingleSelection);

            m_overlay = new DropIndicatorOverlay(viewport());
            m_overlay->setGeometry(viewport()->rect());
        }

        void setReorderHandler(std::function<void(int, int)> handler)
        {
            m_onMoved = std::move(handler);
            if (m_rowsMovedConnected || m_onMoved == nullptr)
            {
                return;
            }
            m_rowsMovedConnected = true;
            connect(model(), &QAbstractItemModel::rowsMoved, this,
                    [this](const QModelIndex &sourceParent, int sourceStart, int sourceEnd,
                           const QModelIndex &destinationParent, int destinationRow)
                    {
                        if (m_onMoved == nullptr || sourceParent.isValid() || destinationParent.isValid()
                            || sourceStart != sourceEnd)
                        {
                            return;
                        }

                        int from = sourceStart;
                        int to = destinationRow;
                        if (to > from)
                        {
                            --to;
                        }
                        if (from < 0 || to < 0 || from == to)
                        {
                            return;
                        }
                        m_onMoved(from, to);
                    });
        }

    protected:
        void resizeEvent(QResizeEvent *event) override
        {
            QListWidget::resizeEvent(event);
            syncOverlayGeometry();
        }

        void scrollContentsBy(int dx, int dy) override
        {
            QListWidget::scrollContentsBy(dx, dy);
            if (m_overlay != nullptr && m_overlay->isVisible() && viewport() != nullptr)
            {
                // Force a fresh indicator against the scrolled item rects.
                updateDropIndicator(viewport()->mapFromGlobal(QCursor::pos()));
            }
        }

        void dragEnterEvent(QDragEnterEvent *event) override
        {
            QListWidget::dragEnterEvent(event);
            syncOverlayGeometry();
            m_overlay->show();
            m_overlay->raise();
            updateDropIndicator(event->position().toPoint());
        }

        void dragMoveEvent(QDragMoveEvent *event) override
        {
            QListWidget::dragMoveEvent(event);
            updateDropIndicator(event->position().toPoint());
        }

        void dragLeaveEvent(QDragLeaveEvent *event) override
        {
            QListWidget::dragLeaveEvent(event);
            m_overlay->clearIndicator();
        }

        void dropEvent(QDropEvent *event) override
        {
            QListWidget::dropEvent(event);
            m_overlay->clearIndicator();
        }

    private:
        void syncOverlayGeometry()
        {
            if (m_overlay == nullptr || viewport() == nullptr)
            {
                return;
            }
            m_overlay->setGeometry(viewport()->rect());
            m_overlay->raise();
        }

        void updateDropIndicator(const QPoint &viewportPos)
        {
            syncOverlayGeometry();
            m_overlay->show();
            m_overlay->raise();

            int indicatorY = -1;
            if (count() <= 0)
            {
                indicatorY = 8;
            }
            else
            {
                QListWidgetItem *hovered = itemAt(viewportPos);
                if (hovered == nullptr)
                {
                    QListWidgetItem *first = item(0);
                    QListWidgetItem *last = item(count() - 1);
                    const QRect firstRect = visualItemRect(first);
                    const QRect lastRect = visualItemRect(last);
                    indicatorY = viewportPos.y() < firstRect.center().y()
                                     ? firstRect.top()
                                     : lastRect.bottom();
                }
                else
                {
                    const QRect rect = visualItemRect(hovered);
                    indicatorY = viewportPos.y() < rect.center().y() ? rect.top() : rect.bottom();
                }
            }

            // Keep the line inside the viewport so end caps stay visible.
            indicatorY = std::clamp(indicatorY, 4, std::max(4, viewport()->height() - 4));
            m_overlay->setIndicatorY(indicatorY);
        }

        DropIndicatorOverlay *m_overlay{nullptr};
        std::function<void(int, int)> m_onMoved;
        bool m_rowsMovedConnected{false};
    };

    void enableListDragReorder(ReorderListWidget *list, const std::function<void(int, int)> &onMoved)
    {
        if (list == nullptr)
        {
            return;
        }
        list->setReorderHandler(onMoved);
    }

    QToolButton *makeCollapseToggle(const QString &title, QWidget *parent, bool startExpanded = true)
    {
        auto *toggle = new QToolButton(parent);
        toggle->setText(title);
        toggle->setCheckable(true);
        toggle->setChecked(startExpanded);
        toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        toggle->setArrowType(startExpanded ? Qt::DownArrow : Qt::RightArrow);
        toggle->setAutoRaise(true);
        toggle->setObjectName("sectionCollapseToggle");
        toggle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        toggle->setCursor(Qt::PointingHandCursor);
        return toggle;
    }

    constexpr auto kSectionCollapsedProperty = "sectionCollapsed";
    constexpr auto kExpandedMinHeightProperty = "expandedMinHeight";
    constexpr auto kTopPackHostName = "splitterTopPackHost";

    /// @brief Hosts a vertical splitter above an external stretch so leftover
    /// space sits under the last section with no trailing splitter handle.
    QWidget *installTopPackHost(QSplitter *splitter)
    {
        auto *host = new QWidget();
        host->setObjectName(QString::fromLatin1(kTopPackHostName));
        auto *layout = new QVBoxLayout(host);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        layout->addWidget(splitter, 1);
        layout->addStretch(0);
        return host;
    }

    void packSplitterSectionsToTop(QSplitter *splitter)
    {
        if (splitter == nullptr || splitter->orientation() != Qt::Vertical || splitter->count() <= 0)
        {
            return;
        }

        QList<int> sizes = splitter->sizes();
        while (sizes.size() < splitter->count())
        {
            sizes.append(0);
        }

        bool anyExpanded = false;
        int lastExpanded = -1;
        for (int i = 0; i < splitter->count(); ++i)
        {
            QWidget *section = splitter->widget(i);
            const bool collapsed = section->property(kSectionCollapsedProperty).toBool();
            if (collapsed)
            {
                int headerHeight = section->minimumHeight();
                if (headerHeight <= 0)
                {
                    headerHeight = section->maximumHeight();
                }
                if (headerHeight <= 0 || headerHeight >= QWIDGETSIZE_MAX / 2)
                {
                    headerHeight = section->sizeHint().height();
                }
                sizes[i] = std::max(1, headerHeight);
                splitter->setStretchFactor(i, 0);
            }
            else
            {
                anyExpanded = true;
                lastExpanded = i;
                splitter->setStretchFactor(i, 1);
                const int floorHeight = std::max(section->minimumHeight(), section->minimumSizeHint().height());
                if (sizes[i] < floorHeight)
                {
                    sizes[i] = floorHeight;
                }
            }
        }

        const int handleSpace = splitter->handleWidth() * std::max(0, splitter->count() - 1);
        int sectionSum = 0;
        for (int size : sizes)
        {
            sectionSum += size;
        }
        const int contentSum = sectionSum + handleSpace;

        if (auto *host = splitter->parentWidget();
            host != nullptr && host->objectName() == QLatin1String(kTopPackHostName))
        {
            if (auto *hostLayout = qobject_cast<QVBoxLayout *>(host->layout()))
            {
                // Expanded: splitter fills the host. Collapsed: stretch below
                // absorbs leftover so headers stay top-packed.
                hostLayout->setStretch(0, anyExpanded ? 1 : 0);
                if (hostLayout->count() > 1)
                {
                    hostLayout->setStretch(1, anyExpanded ? 0 : 1);
                }
            }

            if (anyExpanded)
            {
                const int expandedMin = splitter->property(kExpandedMinHeightProperty).toInt();
                splitter->setMinimumHeight(expandedMin > 0 ? expandedMin : 0);
                splitter->setMaximumHeight(QWIDGETSIZE_MAX);
                splitter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

                const int available = std::max(contentSum, host->height());
                const int leftover = available - contentSum;
                if (leftover > 0 && lastExpanded >= 0)
                {
                    sizes[lastExpanded] += leftover;
                }
            }
            else
            {
                splitter->setMinimumHeight(0);
                splitter->setMaximumHeight(contentSum);
                splitter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
            }
        }

        splitter->setSizes(sizes);
        splitter->updateGeometry();
    }

    /// @brief Shows/hides @p body and shrinks @p sectionHost so splitter neighbors reclaim space.
    void bindCollapseToggle(QToolButton *toggle, QWidget *body, QWidget *sectionHost = nullptr,
                            int expandedMinHeight = 0)
    {
        if (auto *group = qobject_cast<QGroupBox *>(sectionHost))
        {
            // Title lives on the toggle; drop the native title band so QSS
            // margin-top does not leave a blank strip above the header.
            group->setTitle(QString());
            group->setObjectName(QStringLiteral("collapsibleSection"));
        }

        const auto apply = [toggle, body, sectionHost, expandedMinHeight](bool expanded)
        {
            body->setVisible(expanded);
            toggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
            if (sectionHost == nullptr)
            {
                return;
            }

            sectionHost->setProperty(kSectionCollapsedProperty, !expanded);

            if (expanded)
            {
                sectionHost->setMaximumHeight(QWIDGETSIZE_MAX);
                if (expandedMinHeight > 0)
                {
                    sectionHost->setMinimumHeight(expandedMinHeight);
                }
                else
                {
                    sectionHost->setMinimumHeight(0);
                }
            }
            else
            {
                // Lock to the header band so splitter drags cannot erase the section.
                sectionHost->setMaximumHeight(QWIDGETSIZE_MAX);
                sectionHost->adjustSize();
                const int headerHeight = std::max(1, sectionHost->sizeHint().height());
                sectionHost->setMinimumHeight(headerHeight);
                sectionHost->setMaximumHeight(headerHeight);
            }
            sectionHost->updateGeometry();

            if (auto *splitter = qobject_cast<QSplitter *>(sectionHost->parentWidget()))
            {
                packSplitterSectionsToTop(splitter);
            }
        };

        QObject::connect(toggle, &QToolButton::toggled, body, apply);
        apply(toggle->isChecked());
    }
}

SettingsWindow::SettingsWindow(QWidget *parent)
    : QWidget(parent)
{
    setWindowTitle("WheelTime Settings");
    resize(1180, 760);
    setObjectName("settingsWindow");
    // QWidget subclasses need this for QSS background/border painting;
    // without it the styled rounded panel is never drawn and the dark
    // overlay tint shows through between the group boxes.
    setAttribute(Qt::WA_StyledBackground, true);
    setAttribute(Qt::WA_DeleteOnClose, false);
    setAttribute(Qt::WA_QuitOnClose, false);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 16, 16, 16);
    root->setSpacing(12);
    auto *splitter = new QSplitter(Qt::Horizontal, this);
    root->addWidget(splitter, 1);

    auto *leftPane = new QWidget();
    leftPane->setObjectName("settingsSidebar");
    auto *leftLayout = new QVBoxLayout(leftPane);
    leftLayout->setContentsMargins(8, 8, 8, 8);
    leftLayout->setSpacing(0);

    auto *leftSplit = new QSplitter(Qt::Vertical, leftPane);
    leftSplit->setChildrenCollapsible(false);
    leftSplit->setOpaqueResize(true);

    m_globalGroup = new QGroupBox(leftSplit);
    auto *graphicsToggle = makeCollapseToggle("Global", m_globalGroup);
    auto *graphicsBody = new QWidget(m_globalGroup);
    auto *graphicsForm = new QFormLayout(graphicsBody);
    graphicsForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    graphicsForm->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    graphicsForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    graphicsForm->setHorizontalSpacing(12);
    graphicsForm->setSizeConstraint(QLayout::SetMinimumSize);

    m_darkModeCheck = new QCheckBox("Dark Mode", graphicsBody);
    m_darkModeCheck->setObjectName("darkModeToggle");
    m_darkModeCheck->setToolTip("Switches the built-in light and dark look. A theme overlay, if set, still applies on top.");
    graphicsForm->addRow(m_darkModeCheck);

    m_startInTrayCheck = new QCheckBox("Start in the tray", graphicsBody);
    m_startInTrayCheck->setToolTip(
        "On launch, stay in the system tray instead of opening Settings. "
        "Takes effect the next time WheelTime starts.");
    graphicsForm->addRow(m_startInTrayCheck);

    m_gameMouseCaptureCombo = new QComboBox(graphicsBody);
    m_gameMouseCaptureCombo->addItem("Don't interrupt the game", static_cast<int>(GameMouseCaptureMode::Off));
    m_gameMouseCaptureCombo->addItem("Use a WheelTime cursor", static_cast<int>(GameMouseCaptureMode::Unclip));
    m_gameMouseCaptureCombo->addItem("Take mouse control from the game", static_cast<int>(GameMouseCaptureMode::StealIfLocked));
    m_gameMouseCaptureCombo->setItemData(
        0,
        QStringLiteral("The game keeps the keyboard and mouse. Some games will keep pulling "
                       "the pointer back to the center, which makes the wheel hard to use."),
        Qt::ToolTipRole);
    m_gameMouseCaptureCombo->setItemData(
        1,
        QStringLiteral("The game stays in front. WheelTime draws its own pointer so you can "
                       "still pick a slice, even if the game keeps moving the system pointer. "
                       "Looking around in the game may still happen while the wheel is open."),
        Qt::ToolTipRole);
    m_gameMouseCaptureCombo->setItemData(
        2,
        QStringLiteral("Starts like “Use a WheelTime cursor.” If the game keeps locking or "
                       "recentering the mouse, WheelTime takes over so you can move freely. "
                       "The game may pause."),
        Qt::ToolTipRole);
    m_gameMouseCaptureCombo->view()->setMouseTracking(true);
    const auto syncGameMouseCaptureTooltip = [this]()
    {
        if (m_gameMouseCaptureCombo == nullptr)
        {
            return;
        }
        m_gameMouseCaptureCombo->setToolTip(
            m_gameMouseCaptureCombo->itemData(m_gameMouseCaptureCombo->currentIndex(), Qt::ToolTipRole)
                .toString());
    };
    connect(m_gameMouseCaptureCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [syncGameMouseCaptureTooltip](int)
            { syncGameMouseCaptureTooltip(); });
    syncGameMouseCaptureTooltip();
    graphicsForm->addRow("Game mouse lock", m_gameMouseCaptureCombo);

    auto *overlayRow = new QWidget(graphicsBody);
    auto *overlayLayout = new QHBoxLayout(overlayRow);
    overlayLayout->setContentsMargins(0, 0, 0, 0);
    overlayLayout->setSpacing(8);
    m_themeOverlayEdit = new QLineEdit(overlayRow);
    m_themeOverlayEdit->setPlaceholderText("Optional extra style file");
    m_themeOverlayEdit->setToolTip(
        "An optional extra style file that tweaks colors and fonts on top of Light/Dark mode. "
        "Leave empty to use the built-in look.");
    m_browseThemeOverlayButton = new QPushButton("Browse...", overlayRow);
    m_clearThemeOverlayButton = new QPushButton("Clear", overlayRow);
    overlayLayout->addWidget(m_themeOverlayEdit, 1);
    overlayLayout->addWidget(m_browseThemeOverlayButton);
    overlayLayout->addWidget(m_clearThemeOverlayButton);
    graphicsForm->addRow("Theme overlay", overlayRow);

    m_radiusFractionSpin = new QDoubleSpinBox(graphicsBody);
    m_radiusFractionSpin->setRange(kMinButtonRadiusFraction * 100.0, kMaxButtonRadiusFraction * 100.0);
    m_radiusFractionSpin->setSingleStep(1.0);
    m_radiusFractionSpin->setDecimals(1);
    m_radiusFractionSpin->setSuffix(" %");
    m_radiusFractionSpin->setToolTip(
        "How far the buttons sit from the center of the wheel, as a percent of the screen's shorter side.");
    sizeRiceSpin(m_radiusFractionSpin);
    m_radiusFixedCheck = new QCheckBox("Fixed px", graphicsBody);
    m_radiusFixedCheck->setToolTip("Use a fixed pixel distance instead of scaling with the screen.");
    m_radiusPxSpin = new QSpinBox(graphicsBody);
    m_radiusPxSpin->setRange(1, 2000);
    m_radiusPxSpin->setSuffix(" px");
    sizeRiceSpin(m_radiusPxSpin);
    graphicsForm->addRow("Ring radius",
                         riceControlRow(graphicsBody, m_radiusFractionSpin, m_radiusFixedCheck, m_radiusPxSpin));

    m_startAngleSpin = new QDoubleSpinBox(graphicsBody);
    m_startAngleSpin->setRange(-360.0, 360.0);
    m_startAngleSpin->setSingleStep(5.0);
    m_startAngleSpin->setDecimals(1);
    m_startAngleSpin->setSuffix(" deg");
    m_startAngleSpin->setToolTip(
        "Rotates the whole wheel. 0 puts the first button at the top. Positive values turn it clockwise.");
    sizeRiceSpin(m_startAngleSpin);
    graphicsForm->addRow("Start angle", riceControlRow(graphicsBody, m_startAngleSpin));

    m_deadzoneFractionSpin = new QDoubleSpinBox(graphicsBody);
    m_deadzoneFractionSpin->setRange(0.0, 100.0);
    m_deadzoneFractionSpin->setSingleStep(1.0);
    m_deadzoneFractionSpin->setDecimals(1);
    m_deadzoneFractionSpin->setSuffix(" %");
    m_deadzoneFractionSpin->setToolTip(
        "Ignores the pointer near the center of the wheel so nothing is selected. 0 turns this off.");
    sizeRiceSpin(m_deadzoneFractionSpin);
    m_deadzoneFixedCheck = new QCheckBox("Fixed px", graphicsBody);
    m_deadzoneFixedCheck->setToolTip("Use a fixed pixel radius instead of scaling with the screen.");
    m_deadzonePxSpin = new QSpinBox(graphicsBody);
    m_deadzonePxSpin->setRange(0, 2000);
    m_deadzonePxSpin->setSuffix(" px");
    sizeRiceSpin(m_deadzonePxSpin);
    graphicsForm->addRow("Center deadzone",
                         riceControlRow(graphicsBody, m_deadzoneFractionSpin, m_deadzoneFixedCheck, m_deadzonePxSpin));

    m_mouseOpenOffsetXSpin = new QDoubleSpinBox(graphicsBody);
    m_mouseOpenOffsetXSpin->setRange(kMinMouseOpenOffsetFraction * 100.0, kMaxMouseOpenOffsetFraction * 100.0);
    m_mouseOpenOffsetXSpin->setSingleStep(1.0);
    m_mouseOpenOffsetXSpin->setDecimals(1);
    m_mouseOpenOffsetXSpin->setSuffix(" %");
    m_mouseOpenOffsetXSpin->setPrefix("X ");
    m_mouseOpenOffsetXSpin->setToolTip(
        "When Center mouse on open is on, how far right of the wheel center to place the pointer, "
        "as a percent of the screen width. Negative is left.");
    m_mouseOpenOffsetYSpin = new QDoubleSpinBox(graphicsBody);
    m_mouseOpenOffsetYSpin->setRange(kMinMouseOpenOffsetFraction * 100.0, kMaxMouseOpenOffsetFraction * 100.0);
    m_mouseOpenOffsetYSpin->setSingleStep(1.0);
    m_mouseOpenOffsetYSpin->setDecimals(1);
    m_mouseOpenOffsetYSpin->setSuffix(" %");
    m_mouseOpenOffsetYSpin->setPrefix("Y ");
    m_mouseOpenOffsetYSpin->setToolTip(
        "How far above the wheel center, as a percent of the screen height. Negative is down.");
    m_mouseOpenOffsetYSpin->setValue(kDefaultMouseOpenOffsetYFraction * 100.0);
    sizeRiceSpin(m_mouseOpenOffsetXSpin);
    sizeRiceSpin(m_mouseOpenOffsetYSpin);
    m_mouseOpenOffsetXSpin->setMinimumWidth(118);
    m_mouseOpenOffsetYSpin->setMinimumWidth(118);
    graphicsForm->addRow("Mouse on open",
                         riceControlColumn(graphicsBody, m_mouseOpenOffsetXSpin, m_mouseOpenOffsetYSpin));

    auto *graphicsLayout = new QVBoxLayout(m_globalGroup);
    graphicsLayout->setContentsMargins(8, 8, 8, 8);
    graphicsLayout->setSpacing(6);
    auto *graphicsScroll = wrapInScrollArea(graphicsBody, m_globalGroup, true);
    graphicsLayout->addWidget(graphicsToggle);
    graphicsLayout->addWidget(graphicsScroll);
    lockFormLabelsToFullText(graphicsForm);
    lockScrollContentToHint(graphicsBody);
    bindCollapseToggle(graphicsToggle, graphicsScroll, m_globalGroup, 140);

    auto *menusGroup = new QGroupBox(leftSplit);
    auto *menusOuter = new QVBoxLayout(menusGroup);
    menusOuter->setContentsMargins(8, 8, 8, 8);
    menusOuter->setSpacing(6);
    auto *menusToggle = makeCollapseToggle("Menus", menusGroup);
    auto *menusBody = new QWidget(menusGroup);
    auto *menusLayout = new QVBoxLayout(menusBody);
    menusLayout->setContentsMargins(0, 0, 0, 0);
    m_menuSearchEdit = new QLineEdit(menusBody);
    m_menuSearchEdit->setObjectName("menuSearch");
    m_menuSearchEdit->setPlaceholderText("Search menus...");
    m_menuSearchEdit->setClearButtonEnabled(true);
    menusLayout->addWidget(m_menuSearchEdit);
    m_menuList = new QListWidget(menusBody);
    m_menuList->setObjectName("menuList");
    menusLayout->addWidget(m_menuList);
    auto *menuButtons = new QHBoxLayout();
    auto *addMenuButton = new QPushButton("Add Menu", menusBody);
    auto *removeMenuButton = new QPushButton("Delete Menu", menusBody);
    menuButtons->addWidget(addMenuButton);
    menuButtons->addWidget(removeMenuButton);
    menusLayout->addLayout(menuButtons);
    menusOuter->addWidget(menusToggle);
    menusOuter->addWidget(menusBody);
    bindCollapseToggle(menusToggle, menusBody, menusGroup, 140);

    auto *actionsGroup = new QGroupBox(leftSplit);
    auto *actionsOuter = new QVBoxLayout(actionsGroup);
    actionsOuter->setContentsMargins(8, 8, 8, 8);
    actionsOuter->setSpacing(6);
    auto *actionsToggle = makeCollapseToggle("Actions", actionsGroup);
    auto *actionsBody = new QWidget(actionsGroup);
    auto *actionsLayout = new QVBoxLayout(actionsBody);
    actionsLayout->setContentsMargins(0, 0, 0, 0);
    m_actionSearchEdit = new QLineEdit(actionsBody);
    m_actionSearchEdit->setObjectName("actionSearch");
    m_actionSearchEdit->setPlaceholderText("Search actions...");
    m_actionSearchEdit->setClearButtonEnabled(true);
    actionsLayout->addWidget(m_actionSearchEdit);
    m_actionList = new QListWidget(actionsBody);
    m_actionList->setObjectName("actionList");
    actionsLayout->addWidget(m_actionList);
    auto *actionButtons = new QHBoxLayout();
    auto *addActionButton = new QPushButton("Add Action", actionsBody);
    auto *removeActionButton = new QPushButton("Delete Action", actionsBody);
    actionButtons->addWidget(addActionButton);
    actionButtons->addWidget(removeActionButton);
    actionsLayout->addLayout(actionButtons);
    actionsOuter->addWidget(actionsToggle);
    actionsOuter->addWidget(actionsBody);
    bindCollapseToggle(actionsToggle, actionsBody, actionsGroup, 140);

    leftSplit->addWidget(m_globalGroup);
    leftSplit->addWidget(menusGroup);
    leftSplit->addWidget(actionsGroup);
    leftSplit->setStretchFactor(0, 1);
    leftSplit->setStretchFactor(1, 1);
    leftSplit->setStretchFactor(2, 1);
    leftSplit->setSizes({240, 260, 260});
    leftLayout->addWidget(installTopPackHost(leftSplit), 1);
    packSplitterSectionsToTop(leftSplit);

    splitter->addWidget(leftPane);
    leftPane->setMinimumWidth(300);

    m_editorStack = new QStackedWidget(splitter);
    m_editorStack->setObjectName("settingsEditorStack");
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    splitter->setCollapsible(0, false);
    splitter->setCollapsible(1, false);
    splitter->setSizes({360, 820});

    m_emptyEditor = new QWidget(m_editorStack);
    m_emptyEditor->setObjectName("emptyEditor");
    auto *emptyLayout = new QVBoxLayout(m_emptyEditor);
    emptyLayout->addStretch();
    auto *emptyLabel = new QLabel("Select a menu or action to edit.", m_emptyEditor);
    emptyLabel->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(emptyLabel);
    emptyLayout->addStretch();

    m_menuEditor = new QWidget(m_editorStack);
    m_menuEditor->setObjectName("menuEditor");
    auto *menuEditorLayout = new QVBoxLayout(m_menuEditor);
    menuEditorLayout->setContentsMargins(12, 12, 12, 12);
    menuEditorLayout->setSpacing(12);

    // Vertical splitter lets the user rebalance the sections; the scroll area
    // takes over once the sections hit their minimum heights.
    auto *menuEditorSplit = new QSplitter(Qt::Vertical);
    menuEditorSplit->setChildrenCollapsible(false);

    auto *menuSettingsGroup = new QGroupBox(m_menuEditor);
    auto *menuSettingsOuter = new QVBoxLayout(menuSettingsGroup);
    menuSettingsOuter->setContentsMargins(8, 8, 8, 8);
    menuSettingsOuter->setSpacing(6);
    auto *menuSettingsToggle = makeCollapseToggle("Menu Settings", menuSettingsGroup);
    auto *menuSettingsBody = new QWidget(menuSettingsGroup);
    auto *menuForm = new QFormLayout(menuSettingsBody);
    m_menuNameEdit = new QLineEdit(menuSettingsBody);
    m_keystrokeRecordButton = new QPushButton("Unassigned", menuSettingsBody);
    m_keystrokeClearButton = new QPushButton("✕", menuSettingsBody);
    m_keystrokeClearButton->setObjectName("keystrokeClearButton");
    m_keystrokeClearButton->setFixedWidth(30);
    m_keystrokeClearButton->setCursor(Qt::PointingHandCursor);
    m_keystrokeClearButton->setToolTip("Clear the assigned hotkey.");

    auto *keystrokeLayout = new QHBoxLayout();
    keystrokeLayout->addWidget(m_keystrokeRecordButton);
    keystrokeLayout->addWidget(m_keystrokeClearButton);
    keystrokeLayout->setContentsMargins(0, 0, 0, 0);

    m_keystrokeRecordButton->installEventFilter(this);
    m_useLowLevelHookCheck = new QCheckBox("Allow reserved shortcuts (Win+R, Win+S)", menuSettingsBody);
    m_useLowLevelHookCheck->setToolTip(
        QStringLiteral("Lets this menu's hotkey work even when Windows normally reserves it, "
                       "such as Win+R or Win+S. Other keyboard tools may conflict, and it may "
                       "not work while an Administrator window is in front."));
    m_executeOnReleaseCheck = new QCheckBox("Execute on release", menuSettingsBody);
    m_executeOnReleaseCheck->setToolTip(
        "Runs the highlighted slice when you let go of the hotkey, instead of needing a click.");
    m_exitOnActionCheck = new QCheckBox("Exit on action", menuSettingsBody);
    m_exitOnActionCheck->setToolTip("Closes the wheel after a slice runs.");
    m_centerMouseOnOpenCheck = new QCheckBox("Center mouse on open", menuSettingsBody);
    m_centerMouseOnOpenCheck->setToolTip(
        QStringLiteral("Moves the pointer to the wheel when this menu opens. How far from the "
                       "center is set under Global → Mouse on open, unless this menu overrides it."));
    m_restoreMouseOnCloseCheck = new QCheckBox("Restore mouse on close", menuSettingsBody);
    m_restoreMouseOnCloseCheck->setToolTip("Puts the pointer back where it was when the wheel opened.");
    m_deferUntilExitCheck = new QCheckBox("Defer actions until exit", menuSettingsBody);
    m_deferUntilExitCheck->setToolTip(
        QStringLiteral("Holds chosen actions until the wheel closes, then runs them in order. "
                       "Turn on Exit on action if you want one pick to close the wheel first, then run."));
    menuForm->addRow("Menu Name", m_menuNameEdit);
    menuForm->addRow("Trigger Keystroke", keystrokeLayout);
    menuForm->addRow("", m_useLowLevelHookCheck);
    menuForm->addRow("", m_executeOnReleaseCheck);
    menuForm->addRow("", m_exitOnActionCheck);
    menuForm->addRow("", m_centerMouseOnOpenCheck);
    menuForm->addRow("", m_restoreMouseOnCloseCheck);
    menuForm->addRow("", m_deferUntilExitCheck);
    menuSettingsOuter->addWidget(menuSettingsToggle);
    // Scroll + low section floor (like Global) so splitter handles can move.
    auto *menuSettingsScroll = wrapInScrollArea(menuSettingsBody, menuSettingsGroup);
    menuSettingsScroll->setMinimumHeight(0);
    menuSettingsOuter->addWidget(menuSettingsScroll, 1);
    lockFormLabelsToFullText(menuForm);
    lockScrollContentToHint(menuSettingsBody);
    menuSettingsGroup->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    bindCollapseToggle(menuSettingsToggle, menuSettingsScroll, menuSettingsGroup, 140);

    auto *layoutOverridesGroup = new QGroupBox(m_menuEditor);
    auto *layoutOverridesOuter = new QVBoxLayout(layoutOverridesGroup);
    layoutOverridesOuter->setContentsMargins(8, 8, 8, 8);
    layoutOverridesOuter->setSpacing(6);
    auto *layoutOverridesToggle = makeCollapseToggle("Layout overrides", layoutOverridesGroup);
    auto *layoutOverridesBody = new QWidget(layoutOverridesGroup);
    auto *layoutOverridesForm = new QFormLayout(layoutOverridesBody);
    layoutOverridesForm->setContentsMargins(0, 4, 0, 0);
    layoutOverridesForm->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
    layoutOverridesForm->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    layoutOverridesForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    layoutOverridesForm->setHorizontalSpacing(12);

    m_overrideRadiusCheck = new QCheckBox("Override", layoutOverridesBody);
    m_menuRadiusFractionSpin = new QDoubleSpinBox(layoutOverridesBody);
    m_menuRadiusFractionSpin->setRange(kMinButtonRadiusFraction * 100.0, kMaxButtonRadiusFraction * 100.0);
    m_menuRadiusFractionSpin->setSingleStep(1.0);
    m_menuRadiusFractionSpin->setDecimals(1);
    m_menuRadiusFractionSpin->setSuffix(" %");
    sizeRiceSpin(m_menuRadiusFractionSpin);
    m_menuRadiusFixedCheck = new QCheckBox("Fixed px", layoutOverridesBody);
    m_menuRadiusFixedCheck->setToolTip("Use a fixed pixel distance instead of scaling with the screen.");
    m_menuRadiusPxSpin = new QSpinBox(layoutOverridesBody);
    m_menuRadiusPxSpin->setRange(1, 2000);
    m_menuRadiusPxSpin->setSuffix(" px");
    sizeRiceSpin(m_menuRadiusPxSpin);
    auto *menuRadiusControls = riceControlRow(layoutOverridesBody, m_menuRadiusFractionSpin,
                                              m_menuRadiusFixedCheck, m_menuRadiusPxSpin);
    auto *menuRadiusRow = new QWidget(layoutOverridesBody);
    auto *menuRadiusRowLayout = new QHBoxLayout(menuRadiusRow);
    menuRadiusRowLayout->setContentsMargins(0, 0, 0, 0);
    menuRadiusRowLayout->setSpacing(8);
    menuRadiusRowLayout->addWidget(m_overrideRadiusCheck, 0, Qt::AlignVCenter);
    menuRadiusRowLayout->addWidget(menuRadiusControls, 1);
    layoutOverridesForm->addRow("Ring radius", menuRadiusRow);

    m_overrideStartAngleCheck = new QCheckBox("Override", layoutOverridesBody);
    m_menuStartAngleSpin = new QDoubleSpinBox(layoutOverridesBody);
    m_menuStartAngleSpin->setRange(-360.0, 360.0);
    m_menuStartAngleSpin->setSingleStep(5.0);
    m_menuStartAngleSpin->setDecimals(1);
    m_menuStartAngleSpin->setSuffix(" deg");
    sizeRiceSpin(m_menuStartAngleSpin);
    auto *menuAngleControls = riceControlRow(layoutOverridesBody, m_menuStartAngleSpin);
    auto *menuAngleRow = new QWidget(layoutOverridesBody);
    auto *menuAngleRowLayout = new QHBoxLayout(menuAngleRow);
    menuAngleRowLayout->setContentsMargins(0, 0, 0, 0);
    menuAngleRowLayout->setSpacing(8);
    menuAngleRowLayout->addWidget(m_overrideStartAngleCheck, 0, Qt::AlignVCenter);
    menuAngleRowLayout->addWidget(menuAngleControls, 1);
    layoutOverridesForm->addRow("Start angle", menuAngleRow);

    m_overrideDeadzoneCheck = new QCheckBox("Override", layoutOverridesBody);
    m_menuDeadzoneFractionSpin = new QDoubleSpinBox(layoutOverridesBody);
    m_menuDeadzoneFractionSpin->setRange(0.0, 100.0);
    m_menuDeadzoneFractionSpin->setSingleStep(1.0);
    m_menuDeadzoneFractionSpin->setDecimals(1);
    m_menuDeadzoneFractionSpin->setSuffix(" %");
    sizeRiceSpin(m_menuDeadzoneFractionSpin);
    m_menuDeadzoneFixedCheck = new QCheckBox("Fixed px", layoutOverridesBody);
    m_menuDeadzoneFixedCheck->setToolTip("Use a fixed pixel radius instead of scaling with the screen.");
    m_menuDeadzonePxSpin = new QSpinBox(layoutOverridesBody);
    m_menuDeadzonePxSpin->setRange(0, 2000);
    m_menuDeadzonePxSpin->setSuffix(" px");
    sizeRiceSpin(m_menuDeadzonePxSpin);
    auto *menuDeadzoneControls = riceControlRow(layoutOverridesBody, m_menuDeadzoneFractionSpin,
                                                m_menuDeadzoneFixedCheck, m_menuDeadzonePxSpin);
    auto *menuDeadzoneRow = new QWidget(layoutOverridesBody);
    auto *menuDeadzoneRowLayout = new QHBoxLayout(menuDeadzoneRow);
    menuDeadzoneRowLayout->setContentsMargins(0, 0, 0, 0);
    menuDeadzoneRowLayout->setSpacing(8);
    menuDeadzoneRowLayout->addWidget(m_overrideDeadzoneCheck, 0, Qt::AlignVCenter);
    menuDeadzoneRowLayout->addWidget(menuDeadzoneControls, 1);
    layoutOverridesForm->addRow("Center deadzone", menuDeadzoneRow);

    m_overrideMouseOpenOffsetCheck = new QCheckBox("Override", layoutOverridesBody);
    m_menuMouseOpenOffsetXSpin = new QDoubleSpinBox(layoutOverridesBody);
    m_menuMouseOpenOffsetXSpin->setRange(kMinMouseOpenOffsetFraction * 100.0,
                                         kMaxMouseOpenOffsetFraction * 100.0);
    m_menuMouseOpenOffsetXSpin->setSingleStep(1.0);
    m_menuMouseOpenOffsetXSpin->setDecimals(1);
    m_menuMouseOpenOffsetXSpin->setSuffix(" %");
    m_menuMouseOpenOffsetXSpin->setPrefix("X ");
    m_menuMouseOpenOffsetYSpin = new QDoubleSpinBox(layoutOverridesBody);
    m_menuMouseOpenOffsetYSpin->setRange(kMinMouseOpenOffsetFraction * 100.0,
                                         kMaxMouseOpenOffsetFraction * 100.0);
    m_menuMouseOpenOffsetYSpin->setSingleStep(1.0);
    m_menuMouseOpenOffsetYSpin->setDecimals(1);
    m_menuMouseOpenOffsetYSpin->setSuffix(" %");
    m_menuMouseOpenOffsetYSpin->setPrefix("Y ");
    m_menuMouseOpenOffsetYSpin->setValue(kDefaultMouseOpenOffsetYFraction * 100.0);
    sizeRiceSpin(m_menuMouseOpenOffsetXSpin);
    sizeRiceSpin(m_menuMouseOpenOffsetYSpin);
    m_menuMouseOpenOffsetXSpin->setMinimumWidth(118);
    m_menuMouseOpenOffsetYSpin->setMinimumWidth(118);
    auto *menuMouseControls = riceControlColumn(layoutOverridesBody, m_menuMouseOpenOffsetXSpin,
                                                m_menuMouseOpenOffsetYSpin);
    auto *menuMouseRow = new QWidget(layoutOverridesBody);
    auto *menuMouseRowLayout = new QHBoxLayout(menuMouseRow);
    menuMouseRowLayout->setContentsMargins(0, 0, 0, 0);
    menuMouseRowLayout->setSpacing(8);
    menuMouseRowLayout->addWidget(m_overrideMouseOpenOffsetCheck, 0, Qt::AlignVCenter);
    menuMouseRowLayout->addWidget(menuMouseControls, 1);
    layoutOverridesForm->addRow("Mouse on open", menuMouseRow);

    layoutOverridesOuter->addWidget(layoutOverridesToggle);
    auto *layoutOverridesScroll = wrapInScrollArea(layoutOverridesBody, layoutOverridesGroup);
    layoutOverridesScroll->setMinimumHeight(0);
    layoutOverridesOuter->addWidget(layoutOverridesScroll, 1);
    lockScrollContentToHint(layoutOverridesBody);
    layoutOverridesGroup->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    bindCollapseToggle(layoutOverridesToggle, layoutOverridesScroll, layoutOverridesGroup, 140);
    menuEditorSplit->addWidget(menuSettingsGroup);
    menuEditorSplit->addWidget(layoutOverridesGroup);

    auto *slotsGroup = new QGroupBox(m_menuEditor);
    auto *slotsOuter = new QVBoxLayout(slotsGroup);
    slotsOuter->setContentsMargins(8, 8, 8, 8);
    slotsOuter->setSpacing(6);
    auto *slotsToggle = makeCollapseToggle("Wheel Slots", slotsGroup);
    auto *slotsBody = new QWidget(slotsGroup);
    auto *slotsLayout = new QVBoxLayout(slotsBody);
    slotsLayout->setContentsMargins(0, 0, 0, 0);
    m_slotList = new ReorderListWidget(slotsBody);
    m_slotList->setObjectName("slotList");
    m_slotList->setMinimumHeight(72);
    m_slotList->setUniformItemSizes(false);
    m_slotList->setToolTip(QStringLiteral("Drag to reorder. Double-click a slot to open its action."));
    slotsLayout->addWidget(m_slotList, 1);

    // Match Action Items: Add on the left, selector on the right.
    auto *slotButtons = new QHBoxLayout();
    slotButtons->setSpacing(8);
    auto *addSlotButton = new QPushButton("Add", slotsBody);
    addSlotButton->setObjectName(QStringLiteral("listAddButton"));
    m_slotActionCombo = new QComboBox(slotsBody);
    m_slotActionCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_slotActionCombo->setToolTip(QStringLiteral("Action to assign when you click Add."));
    slotButtons->addWidget(addSlotButton, 0);
    slotButtons->addWidget(m_slotActionCombo, 1);
    slotsLayout->addLayout(slotButtons);
    slotsOuter->addWidget(slotsToggle);
    slotsOuter->addWidget(slotsBody);
    slotsGroup->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    bindCollapseToggle(slotsToggle, slotsBody, slotsGroup, 140);
    menuEditorSplit->addWidget(slotsGroup);
    menuEditorSplit->setStretchFactor(0, 0);
    menuEditorSplit->setStretchFactor(1, 0);
    menuEditorSplit->setStretchFactor(2, 1);
    auto *menuEditorHost = installTopPackHost(menuEditorSplit);
    menuEditorLayout->addWidget(wrapInScrollArea(menuEditorHost, m_menuEditor));
    packSplitterSectionsToTop(menuEditorSplit);

    m_actionEditor = new QWidget(m_editorStack);
    m_actionEditor->setObjectName("actionEditor");
    auto *actionEditorLayout = new QVBoxLayout(m_actionEditor);
    actionEditorLayout->setContentsMargins(12, 12, 12, 12);
    actionEditorLayout->setSpacing(12);

    auto *actionEditorSplit = new QSplitter(Qt::Vertical);
    actionEditorSplit->setChildrenCollapsible(false);

    auto *actionSettingsGroup = new QGroupBox(m_actionEditor);
    auto *actionSettingsOuter = new QVBoxLayout(actionSettingsGroup);
    actionSettingsOuter->setContentsMargins(8, 8, 8, 8);
    actionSettingsOuter->setSpacing(6);
    auto *actionSettingsToggle = makeCollapseToggle("Action Settings", actionSettingsGroup);
    auto *actionSettingsBody = new QWidget(actionSettingsGroup);
    auto *actionForm = new QFormLayout(actionSettingsBody);
    m_actionNameEdit = new QLineEdit(actionSettingsBody);
    actionForm->addRow("Action Name", m_actionNameEdit);

    auto *iconRow = new QWidget(actionSettingsBody);
    auto *iconRowLayout = new QHBoxLayout(iconRow);
    iconRowLayout->setContentsMargins(0, 0, 0, 0);
    m_actionIconEdit = new QLineEdit(iconRow);
    m_actionIconEdit->setPlaceholderText("Optional path to PNG/SVG/ICO...");
    m_browseActionIconButton = new QPushButton("Browse...", iconRow);
    m_clearActionIconButton = new QPushButton("Clear", iconRow);
    iconRowLayout->addWidget(m_actionIconEdit, 1);
    iconRowLayout->addWidget(m_browseActionIconButton);
    iconRowLayout->addWidget(m_clearActionIconButton);
    actionForm->addRow("Icon", iconRow);

    m_actionIconPreview = new QLabel(actionSettingsBody);
    m_actionIconPreview->setObjectName("actionIconPreview");
    m_actionIconPreview->setFixedSize(48, 48);
    m_actionIconPreview->setAlignment(Qt::AlignCenter);
    actionForm->addRow("Preview", m_actionIconPreview);

    m_actionChannelSpin = new QSpinBox(actionSettingsBody);
    m_actionChannelSpin->setRange(0, 1000000);
    m_actionChannelSpin->setToolTip(
        "0 lets this action run at the same time as others. Any other number shares a line "
        "with actions using that same number — only one of those runs at a time.");
    actionForm->addRow("Run Channel", m_actionChannelSpin);
    m_actionChannelHelpLabel = new QLabel(actionSettingsBody);
    m_actionChannelHelpLabel->setObjectName("actionChannelHelp");
    m_actionChannelHelpLabel->setWordWrap(true);
    actionForm->addRow("", m_actionChannelHelpLabel);
    m_actionSequenceLabel = new QLabel(actionSettingsBody);
    m_actionSequenceLabel->setWordWrap(true);
    actionForm->addRow("Sequence", m_actionSequenceLabel);
    actionSettingsOuter->addWidget(actionSettingsToggle);
    actionSettingsOuter->addWidget(actionSettingsBody);
    bindCollapseToggle(actionSettingsToggle, actionSettingsBody, actionSettingsGroup);
    actionEditorSplit->addWidget(actionSettingsGroup);

    auto *itemsGroup = new QGroupBox(m_actionEditor);
    auto *itemsOuter = new QVBoxLayout(itemsGroup);
    itemsOuter->setContentsMargins(8, 8, 8, 8);
    itemsOuter->setSpacing(6);
    auto *itemsToggle = makeCollapseToggle("Action Items", itemsGroup);
    auto *itemsBody = new QWidget(itemsGroup);
    auto *itemsLayout = new QVBoxLayout(itemsBody);
    itemsLayout->setContentsMargins(0, 0, 0, 0);
    m_actionItemScroll = new QScrollArea(itemsBody);
    m_actionItemScroll->setObjectName(QStringLiteral("actionItemList"));
    m_actionItemScroll->setWidgetResizable(true);
    m_actionItemScroll->setFrameShape(QFrame::NoFrame);
    m_actionItemScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_actionItemScroll->setMinimumHeight(120);
    m_actionItemScroll->setToolTip(
        QStringLiteral("Expand a row to edit its details. Use the arrows to reorder."));
    m_actionItemListHost = new QWidget(m_actionItemScroll);
    m_actionItemListHost->setObjectName(QStringLiteral("actionItemListHost"));
    m_actionItemListHost->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    m_actionItemListLayout = new QVBoxLayout(m_actionItemListHost);
    m_actionItemListLayout->setContentsMargins(0, 0, 0, 0);
    m_actionItemListLayout->setSpacing(6);
    m_actionItemListLayout->setAlignment(Qt::AlignTop);
    m_actionItemScroll->setWidget(m_actionItemListHost);
    itemsLayout->addWidget(m_actionItemScroll, 1);

    // Match Wheel Slots: Add on the left, type selector on the right.
    auto *itemButtons = new QHBoxLayout();
    itemButtons->setSpacing(8);
    auto *addItemButton = new QPushButton("Add", itemsBody);
    addItemButton->setObjectName(QStringLiteral("listAddButton"));
    m_newItemTypeCombo = new QComboBox(itemsBody);
    m_newItemTypeCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_newItemTypeCombo->setToolTip(QStringLiteral("Item type to add."));
    // Grouped for scanning: input, timing, navigation, history, cancel, advanced.
    const auto addItemType = [this](const QString &label, const QString &typeId)
    {
        m_newItemTypeCombo->addItem(label, typeId);
    };
    addItemType("Launch App", "launch_app");
    addItemType("Press Keystroke", "keystroke");
    addItemType("Mouse Button", "mouse_button");
    addItemType("Mouse Move", "mouse_move");
    addItemType("Mouse Scroll", "mouse_scroll");
    addItemType("Delay", "delay");
    addItemType("Open Menu", "menu");
    addItemType("Search Palette", "search");
    addItemType("Close Launcher", "close");
    addItemType("Nth Recent", "nth_recent");
    addItemType("Nth Frequent", "nth_frequent");
    addItemType("Cancel", "cancel");
    addItemType("Socket Send", "socket");
    addItemType("Custom Script/App (Advanced)", "script");
    itemButtons->addWidget(addItemButton, 0);
    itemButtons->addWidget(m_newItemTypeCombo, 1);
    itemsLayout->addLayout(itemButtons);
    itemsOuter->addWidget(itemsToggle);
    itemsOuter->addWidget(itemsBody);
    itemsGroup->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    bindCollapseToggle(itemsToggle, itemsBody, itemsGroup, 140);
    actionEditorSplit->addWidget(itemsGroup);

    // Shared editors live in a holder until an expanded action-item row hosts them.
    m_itemDetailHolder = new QWidget(m_actionEditor);
    m_itemDetailHolder->hide();
    auto *itemDetailHolderLayout = new QVBoxLayout(m_itemDetailHolder);
    itemDetailHolderLayout->setContentsMargins(0, 0, 0, 0);
    itemDetailHolderLayout->setSpacing(0);
    m_itemDetailStack = new ShrinkingStackedWidget(m_itemDetailHolder);
    m_itemDetailStack->setObjectName("itemDetailStack");
    itemDetailHolderLayout->addWidget(m_itemDetailStack);
    m_itemNonePage = new QWidget(m_itemDetailStack);
    auto *noneLayout = new QVBoxLayout(m_itemNonePage);
    noneLayout->setContentsMargins(0, 0, 0, 0);
    noneLayout->addWidget(new QLabel("This item has no editable settings.", m_itemNonePage));

    m_itemLaunchAppPage = new QWidget(m_itemDetailStack);
    auto *launchForm = new QFormLayout(m_itemLaunchAppPage);
    m_launchPresetCombo = new QComboBox(m_itemLaunchAppPage);
    populateLaunchPresetCombo();
    m_launchCustomPathEdit = new QLineEdit(m_itemLaunchAppPage);
    m_browseLaunchAppButton = new QPushButton("Browse...", m_itemLaunchAppPage);
    launchForm->addRow("App", m_launchPresetCombo);
    launchForm->addRow("Custom Path", m_launchCustomPathEdit);
    launchForm->addRow("", m_browseLaunchAppButton);

    m_itemScriptPage = new QWidget(m_itemDetailStack);
    auto *scriptForm = new QFormLayout(m_itemScriptPage);
    m_scriptPathEdit = new QLineEdit(m_itemScriptPage);
    m_browseScriptButton = new QPushButton("Browse...", m_itemScriptPage);
    scriptForm->addRow("Path", m_scriptPathEdit);
    scriptForm->addRow("", m_browseScriptButton);

    m_itemDelayPage = new QWidget(m_itemDetailStack);
    auto *delayForm = new QFormLayout(m_itemDelayPage);
    m_delaySpin = new QSpinBox(m_itemDelayPage);
    m_delaySpin->setRange(0, 86400000); // up to 24 hours
    delayForm->addRow("Milliseconds", m_delaySpin);

    m_itemClosePage = new QWidget(m_itemDetailStack);
    auto *closeLayout = new QVBoxLayout(m_itemClosePage);
    closeLayout->setContentsMargins(0, 0, 0, 0);
    closeLayout->addWidget(new QLabel("Close has no extra settings.", m_itemClosePage));

    m_itemMenuPage = new QWidget(m_itemDetailStack);
    auto *menuTargetForm = new QFormLayout(m_itemMenuPage);
    m_menuTargetCombo = new QComboBox(m_itemMenuPage);
    menuTargetForm->addRow("Target Menu", m_menuTargetCombo);

    m_itemKeystrokePage = new QWidget(m_itemDetailStack);
    auto *keystrokeForm = new QFormLayout(m_itemKeystrokePage);
    auto *keystrokeModifiers = new QWidget(m_itemKeystrokePage);
    auto *keystrokeModifiersLayout = new QHBoxLayout(keystrokeModifiers);
    keystrokeModifiersLayout->setContentsMargins(0, 0, 0, 0);
    keystrokeModifiersLayout->setSpacing(8);
    m_keystrokeCtrlCheck = new QCheckBox("Ctrl", keystrokeModifiers);
    m_keystrokeAltCheck = new QCheckBox("Alt", keystrokeModifiers);
    m_keystrokeShiftCheck = new QCheckBox("Shift", keystrokeModifiers);
    m_keystrokeWinCheck = new QCheckBox("Win", keystrokeModifiers);
    keystrokeModifiersLayout->addWidget(m_keystrokeCtrlCheck);
    keystrokeModifiersLayout->addWidget(m_keystrokeAltCheck);
    keystrokeModifiersLayout->addWidget(m_keystrokeShiftCheck);
    keystrokeModifiersLayout->addWidget(m_keystrokeWinCheck);
    keystrokeModifiersLayout->addStretch();
    m_keystrokeKeyCombo = new QComboBox(m_itemKeystrokePage);
    populateKeystrokeKeyCombo();
    m_keystrokeHoldSpin = new QDoubleSpinBox(m_itemKeystrokePage);
    m_keystrokeHoldSpin->setRange(0.0, 3600.0); // up to 1 hour
    m_keystrokeHoldSpin->setDecimals(2);
    m_keystrokeHoldSpin->setSingleStep(0.1);
    m_keystrokeHoldSpin->setSuffix(" s");
    m_keystrokeProceedCheck = new QCheckBox("Continue immediately", m_itemKeystrokePage);
    m_keystrokeProceedCheck->setToolTip(
        "Starts the next step right away instead of waiting for this key to be released.");
    keystrokeForm->addRow("Modifiers", keystrokeModifiers);
    keystrokeForm->addRow("Main Key", m_keystrokeKeyCombo);
    keystrokeForm->addRow("Hold Time", m_keystrokeHoldSpin);
    keystrokeForm->addRow("", m_keystrokeProceedCheck);

    m_itemMouseMovePage = new QWidget(m_itemDetailStack);
    auto *mouseMoveForm = new QFormLayout(m_itemMouseMovePage);
    m_mouseMoveXSpin = new QSpinBox(m_itemMouseMovePage);
    m_mouseMoveYSpin = new QSpinBox(m_itemMouseMovePage);
    m_mouseMoveXSpin->setRange(-100000, 100000);
    m_mouseMoveYSpin->setRange(-100000, 100000);
    mouseMoveForm->addRow("X", m_mouseMoveXSpin);
    mouseMoveForm->addRow("Y", m_mouseMoveYSpin);

    m_itemMouseButtonPage = new QWidget(m_itemDetailStack);
    auto *mouseButtonForm = new QFormLayout(m_itemMouseButtonPage);
    auto *mouseButtonModifiers = new QWidget(m_itemMouseButtonPage);
    auto *mouseButtonModifiersLayout = new QHBoxLayout(mouseButtonModifiers);
    mouseButtonModifiersLayout->setContentsMargins(0, 0, 0, 0);
    mouseButtonModifiersLayout->setSpacing(8);
    m_mouseButtonCtrlCheck = new QCheckBox("Ctrl", mouseButtonModifiers);
    m_mouseButtonAltCheck = new QCheckBox("Alt", mouseButtonModifiers);
    m_mouseButtonShiftCheck = new QCheckBox("Shift", mouseButtonModifiers);
    m_mouseButtonWinCheck = new QCheckBox("Win", mouseButtonModifiers);
    mouseButtonModifiersLayout->addWidget(m_mouseButtonCtrlCheck);
    mouseButtonModifiersLayout->addWidget(m_mouseButtonAltCheck);
    mouseButtonModifiersLayout->addWidget(m_mouseButtonShiftCheck);
    mouseButtonModifiersLayout->addWidget(m_mouseButtonWinCheck);
    mouseButtonModifiersLayout->addStretch();
    m_mouseButtonCombo = new QComboBox(m_itemMouseButtonPage);
    m_mouseButtonCombo->addItem("Left", 0);
    m_mouseButtonCombo->addItem("Right", 1);
    m_mouseButtonCombo->addItem("Middle", 2);
    m_mouseButtonHoldSpin = new QDoubleSpinBox(m_itemMouseButtonPage);
    m_mouseButtonHoldSpin->setRange(0.0, 3600.0); // up to 1 hour
    m_mouseButtonHoldSpin->setDecimals(2);
    m_mouseButtonHoldSpin->setSingleStep(0.1);
    m_mouseButtonHoldSpin->setSuffix(" s");
    m_mouseButtonProceedCheck = new QCheckBox("Continue immediately", m_itemMouseButtonPage);
    m_mouseButtonProceedCheck->setToolTip(
        "Starts the next step right away instead of waiting for this click to finish.");
    mouseButtonForm->addRow("Modifiers", mouseButtonModifiers);
    mouseButtonForm->addRow("Button", m_mouseButtonCombo);
    mouseButtonForm->addRow("Hold Time", m_mouseButtonHoldSpin);
    mouseButtonForm->addRow("", m_mouseButtonProceedCheck);

    m_itemMouseScrollPage = new QWidget(m_itemDetailStack);
    auto *mouseScrollForm = new QFormLayout(m_itemMouseScrollPage);
    auto *mouseScrollModifiers = new QWidget(m_itemMouseScrollPage);
    auto *mouseScrollModifiersLayout = new QHBoxLayout(mouseScrollModifiers);
    mouseScrollModifiersLayout->setContentsMargins(0, 0, 0, 0);
    mouseScrollModifiersLayout->setSpacing(8);
    m_mouseScrollCtrlCheck = new QCheckBox("Ctrl", mouseScrollModifiers);
    m_mouseScrollAltCheck = new QCheckBox("Alt", mouseScrollModifiers);
    m_mouseScrollShiftCheck = new QCheckBox("Shift", mouseScrollModifiers);
    m_mouseScrollWinCheck = new QCheckBox("Win", mouseScrollModifiers);
    mouseScrollModifiersLayout->addWidget(m_mouseScrollCtrlCheck);
    mouseScrollModifiersLayout->addWidget(m_mouseScrollAltCheck);
    mouseScrollModifiersLayout->addWidget(m_mouseScrollShiftCheck);
    mouseScrollModifiersLayout->addWidget(m_mouseScrollWinCheck);
    mouseScrollModifiersLayout->addStretch();
    m_mouseScrollDxSpin = new QSpinBox(m_itemMouseScrollPage);
    m_mouseScrollDySpin = new QSpinBox(m_itemMouseScrollPage);
    m_mouseScrollDxSpin->setRange(-12000, 12000);
    m_mouseScrollDySpin->setRange(-12000, 12000);
    m_mouseScrollDxSpin->setSingleStep(120);
    m_mouseScrollDySpin->setSingleStep(120);
    m_mouseScrollIntervalSpin = new QDoubleSpinBox(m_itemMouseScrollPage);
    m_mouseScrollIntervalSpin->setRange(0.001, 5.0);
    m_mouseScrollIntervalSpin->setDecimals(3);
    m_mouseScrollIntervalSpin->setSingleStep(0.001);
    m_mouseScrollIntervalSpin->setSuffix(" s");
    m_mouseScrollIntervalSpin->setValue(0.05);
    m_mouseScrollHoldSpin = new QDoubleSpinBox(m_itemMouseScrollPage);
    m_mouseScrollHoldSpin->setRange(0.0, 3600.0);
    m_mouseScrollHoldSpin->setDecimals(2);
    m_mouseScrollHoldSpin->setSingleStep(0.1);
    m_mouseScrollHoldSpin->setSuffix(" s");
    m_mouseScrollProceedCheck = new QCheckBox("Continue immediately", m_itemMouseScrollPage);
    m_mouseScrollProceedCheck->setToolTip(
        "Starts the next step right away instead of waiting for this scroll to finish.");
    mouseScrollForm->addRow("Modifiers", mouseScrollModifiers);
    mouseScrollForm->addRow("Horizontal", m_mouseScrollDxSpin);
    mouseScrollForm->addRow("Vertical", m_mouseScrollDySpin);
    mouseScrollForm->addRow("Tick Interval", m_mouseScrollIntervalSpin);
    mouseScrollForm->addRow("Hold Time", m_mouseScrollHoldSpin);
    mouseScrollForm->addRow("", m_mouseScrollProceedCheck);

    m_itemCancelPage = new QWidget(m_itemDetailStack);
    auto *cancelForm = new QFormLayout(m_itemCancelPage);
    m_cancelLevelCombo = new QComboBox(m_itemCancelPage);
    m_cancelLevelCombo->addItem("Most Recent", static_cast<int>(CancelLevel::MostRecent));
    m_cancelLevelCombo->addItem("Channel", static_cast<int>(CancelLevel::Channel));
    m_cancelLevelCombo->addItem("All", static_cast<int>(CancelLevel::All));
    m_cancelChannelSpin = new QSpinBox(m_itemCancelPage);
    m_cancelChannelSpin->setRange(0, 1000000);
    m_cancelHelpLabel = new QLabel(m_itemCancelPage);
    m_cancelHelpLabel->setWordWrap(true);
    cancelForm->addRow("Level", m_cancelLevelCombo);
    cancelForm->addRow("Channel", m_cancelChannelSpin);
    cancelForm->addRow(m_cancelHelpLabel);

    m_itemNthPage = new QWidget(m_itemDetailStack);
    auto *nthForm = new QFormLayout(m_itemNthPage);
    m_nthSpin = new QSpinBox(m_itemNthPage);
    m_nthSpin->setRange(1, 1000);
    m_nthHelpLabel = new QLabel(m_itemNthPage);
    m_nthHelpLabel->setWordWrap(true);
    m_resetFrequenciesButton = new QPushButton("Reset all frequencies", m_itemNthPage);
    m_resetFrequenciesButton->setToolTip(
        "Clears how often each action has been used. The recent-actions list is not cleared.");
    m_resetFrequenciesButton->hide();
    nthForm->addRow("N (1 = top)", m_nthSpin);
    nthForm->addRow(m_nthHelpLabel);
    nthForm->addRow(m_resetFrequenciesButton);

    m_itemSocketPage = new QWidget(m_itemDetailStack);
    auto *socketForm = new QFormLayout(m_itemSocketPage);
    m_socketProtocolCombo = new QComboBox(m_itemSocketPage);
    m_socketProtocolCombo->addItem("UDP", static_cast<int>(Platform::SocketProtocol::Udp));
    m_socketProtocolCombo->addItem("TCP", static_cast<int>(Platform::SocketProtocol::Tcp));
    m_socketProtocolCombo->addItem("HTTP", static_cast<int>(Platform::SocketProtocol::Http));
    m_socketProtocolCombo->addItem("WebSocket", static_cast<int>(Platform::SocketProtocol::WebSocket));
    m_socketDestinationEdit = new QLineEdit(m_itemSocketPage);
    m_socketDestinationEdit->setPlaceholderText("host:port or URL");
    m_socketMessageEdit = new QLineEdit(m_itemSocketPage);
    m_socketMessageEdit->setPlaceholderText("Message to send");
    m_socketHttpMethodEdit = new QLineEdit(m_itemSocketPage);
    m_socketHttpMethodEdit->setPlaceholderText("POST");
    m_socketHttpMethodEdit->setText("POST");
    m_socketHelpLabel = new QLabel(m_itemSocketPage);
    m_socketHelpLabel->setWordWrap(true);
    m_socketHelpLabel->setText("UDP/TCP use host:port. HTTP/WebSocket use a full URL.");
    socketForm->addRow("Protocol", m_socketProtocolCombo);
    socketForm->addRow("Destination", m_socketDestinationEdit);
    socketForm->addRow("Message", m_socketMessageEdit);
    socketForm->addRow("HTTP Method", m_socketHttpMethodEdit);
    socketForm->addRow(m_socketHelpLabel);

    m_itemSearchPage = new QWidget(m_itemDetailStack);
    auto *searchForm = new QFormLayout(m_itemSearchPage);
    m_searchActionsCheck = new QCheckBox("Search actions", m_itemSearchPage);
    m_searchProgramsCheck = new QCheckBox("Search programs", m_itemSearchPage);
    m_searchMenusCheck = new QCheckBox("Search menus", m_itemSearchPage);
    m_searchWebCheck = new QCheckBox("Web search fallback", m_itemSearchPage);
    m_searchWebUrlEdit = new QLineEdit(m_itemSearchPage);
    m_searchWebUrlEdit->setPlaceholderText("https://www.google.com/search?q={query}");
    m_searchHelpLabel = new QLabel(m_itemSearchPage);
    m_searchHelpLabel->setWordWrap(true);
    m_searchHelpLabel->setText(
        "Opens the search palette with these filters enabled (still toggleable "
        "in the palette). {query} in the URL is replaced with the search text.");
    searchForm->addRow("Filters", m_searchActionsCheck);
    searchForm->addRow("", m_searchProgramsCheck);
    searchForm->addRow("", m_searchMenusCheck);
    searchForm->addRow("", m_searchWebCheck);
    searchForm->addRow("Web Search URL", m_searchWebUrlEdit);
    searchForm->addRow(m_searchHelpLabel);

    m_itemKeyReleasePage = new QWidget(m_itemDetailStack);
    auto *keyReleaseLayout = new QVBoxLayout(m_itemKeyReleasePage);
    keyReleaseLayout->setContentsMargins(0, 0, 0, 0);
    m_keyReleaseHelpLabel = new QLabel(m_itemKeyReleasePage);
    m_keyReleaseHelpLabel->setWordWrap(true);
    keyReleaseLayout->addWidget(m_keyReleaseHelpLabel);

    m_itemDetailStack->addWidget(m_itemNonePage);
    m_itemDetailStack->addWidget(m_itemLaunchAppPage);
    m_itemDetailStack->addWidget(m_itemScriptPage);
    m_itemDetailStack->addWidget(m_itemDelayPage);
    m_itemDetailStack->addWidget(m_itemClosePage);
    m_itemDetailStack->addWidget(m_itemMenuPage);
    m_itemDetailStack->addWidget(m_itemKeystrokePage);
    m_itemDetailStack->addWidget(m_itemMouseMovePage);
    m_itemDetailStack->addWidget(m_itemMouseButtonPage);
    m_itemDetailStack->addWidget(m_itemMouseScrollPage);
    m_itemDetailStack->addWidget(m_itemCancelPage);
    m_itemDetailStack->addWidget(m_itemNthPage);
    m_itemDetailStack->addWidget(m_itemSocketPage);
    m_itemDetailStack->addWidget(m_itemSearchPage);
    m_itemDetailStack->addWidget(m_itemKeyReleasePage);
    if (auto *shrinking = dynamic_cast<ShrinkingStackedWidget *>(m_itemDetailStack))
    {
        shrinking->shrinkToCurrentPage();
    }
    actionEditorSplit->setStretchFactor(0, 0);
    actionEditorSplit->setStretchFactor(1, 1);
    // Keep the pane near its natural height so the outer settings window
    // does not force a tall scrollable action editor.
    actionEditorSplit->setProperty(
        kExpandedMinHeightProperty,
        actionEditorSplit->minimumSizeHint().height());
    actionEditorSplit->setMinimumHeight(
        actionEditorSplit->property(kExpandedMinHeightProperty).toInt());
    auto *actionEditorHost = installTopPackHost(actionEditorSplit);
    actionEditorLayout->addWidget(wrapInScrollArea(actionEditorHost, m_actionEditor));
    packSplitterSectionsToTop(actionEditorSplit);

    m_editorStack->addWidget(m_emptyEditor);
    m_editorStack->addWidget(m_menuEditor);
    m_editorStack->addWidget(m_actionEditor);

    auto *bottomButtons = new QHBoxLayout();
    bottomButtons->addStretch();
    auto *saveButton = new QPushButton("Save", this);
    auto *closeButton = new QPushButton("Close", this);
    saveButton->setObjectName("primaryButton");
    bottomButtons->addWidget(saveButton);
    bottomButtons->addWidget(closeButton);
    root->addLayout(bottomButtons);

    connect(closeButton, &QPushButton::clicked, this, &QWidget::close);
    connect(saveButton, &QPushButton::clicked, this, [this]()
            {
                QString errorMessage;
                if (!validateWorkingCopy(errorMessage))
                {
                    QMessageBox::warning(this, "Invalid Configuration", errorMessage);
                    return;
                }
                emit saveRequested(); 
                if (m_darkModeCheck) {
                    m_darkModeCheck->setText(m_darkModeCheck->isChecked() ? "Light Mode" : "Dark Mode");
                } });

    connect(m_keystrokeRecordButton, &QPushButton::clicked, this, [this]()
            {
                if (m_isRecordingKeystroke)
                {
                    return;
                }
                m_isRecordingKeystroke = true;
                m_keystrokeRecordButton->setText("Press any key combination...");
                m_keystrokeRecordButton->grabKeyboard();
                // LL capture so shell-reserved chords (Win+R, …) can be recorded;
                // Qt KeyPress alone never sees those.
                App::instance().beginTriggerCapture(
                    [](int mod, int vk, void *userData)
                    {
                        auto *self = static_cast<SettingsWindow *>(userData);
                        QMetaObject::invokeMethod(
                            self,
                            [self, mod, vk]()
                            {
                                self->finishTriggerRecording(mod, vk);
                            },
                            Qt::QueuedConnection);
                    },
                    this);
            });

    connect(m_keystrokeClearButton, &QPushButton::clicked, this, [this]()
            {
                int index = currentMenuIndex();
                if (index >= 0) {
                    m_menus[index].setTriggerMod(0);
                    m_menus[index].setTriggerVk(0);
                    updateKeystrokeButtonText();
                } });

    connect(m_menuSearchEdit, &QLineEdit::textChanged, this, [this](const QString &)
            { applyMenuListFilter(); });
    connect(m_menuList, &QListWidget::currentRowChanged, this, [this](int row)
            {
                if (row >= 0)
                {
                    setSelectedMenu(row);
                } });
    connect(m_menuList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item)
            {
                if (item != nullptr)
                {
                    setSelectedMenu(m_menuList->row(item));
                } });
    connect(m_actionSearchEdit, &QLineEdit::textChanged, this, [this](const QString &)
            { applyActionListFilter(); });
    connect(m_actionList, &QListWidget::currentRowChanged, this, [this](int row)
            {
                if (row >= 0)
                {
                    setSelectedAction(row);
                } });
    connect(m_actionList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item)
            {
                if (item != nullptr)
                {
                    setSelectedAction(m_actionList->row(item));
                } });

    connect(addMenuButton, &QPushButton::clicked, this, [this]()
            {
                Menu menu(0, 0, false, false, true, false, false, "New Menu", {}, makeUniqueMenuId("New Menu"));
                m_menus.push_back(menu);
                refreshLists();
                setSelectedMenu(static_cast<int>(m_menus.size()) - 1); });
    connect(removeMenuButton, &QPushButton::clicked, this, [this]()
            {
                const int index = currentMenuIndex();
                if (index < 0)
                {
                    return;
                }
                const std::string removedMenuId = m_menus[index].id();
                m_menus.erase(m_menus.begin() + index);
                clearMenuReferences(removedMenuId);
                refreshLists();
                refreshEditors(); });
    connect(addActionButton, &QPushButton::clicked, this, [this]()
            {
                m_actions.emplace_back(
                    std::vector<std::unique_ptr<ActionItem>>{},
                    "New Action",
                    "",
                    makeUniqueActionId("New Action"));
                refreshLists();
                setSelectedAction(static_cast<int>(m_actions.size()) - 1); });
    connect(removeActionButton, &QPushButton::clicked, this, [this]()
            {
                const int index = currentActionIndex();
                if (index < 0)
                {
                    return;
                }
                const std::string removedActionId = m_actions[index].id();
                m_actions.erase(m_actions.begin() + index);
                deleteActionReferences(removedActionId);
                refreshLists();
                refreshEditors(); });

    connect(m_menuNameEdit, &QLineEdit::textEdited, this, [this](const QString &text)
            {
                const int index = currentMenuIndex();
                if (index >= 0)
                {
                    m_menus[index].setName(text.toStdString());
                    refreshMenuList();
                } });
    connect(m_useLowLevelHookCheck, &QCheckBox::toggled, this, [this](bool checked)
            {
                const int index = currentMenuIndex();
                if (index >= 0)
                {
                    m_menus[index].setUseLowLevelHook(checked);
                } });
    connect(m_executeOnReleaseCheck, &QCheckBox::toggled, this, [this](bool checked)
            {
                const int index = currentMenuIndex();
                if (index >= 0)
                {
                    m_menus[index].setExecuteOnRelease(checked);
                } });
    connect(m_exitOnActionCheck, &QCheckBox::toggled, this, [this](bool checked)
            {
                const int index = currentMenuIndex();
                if (index >= 0)
                {
                    m_menus[index].setExitOnAction(checked);
                } });
    connect(m_centerMouseOnOpenCheck, &QCheckBox::toggled, this, [this](bool checked)
            {
                const int index = currentMenuIndex();
                if (index >= 0)
                {
                    m_menus[index].setCenterMouseOnOpen(checked);
                } });
    connect(m_restoreMouseOnCloseCheck, &QCheckBox::toggled, this, [this](bool checked)
            {
                const int index = currentMenuIndex();
                if (index >= 0)
                {
                    m_menus[index].setRestoreMouseOnClose(checked);
                } });
    connect(m_deferUntilExitCheck, &QCheckBox::toggled, this, [this](bool checked)
            {
                const int index = currentMenuIndex();
                if (index >= 0)
                {
                    m_menus[index].setDeferUntilExit(checked);
                } });

    const auto bindGlobalRice = [this]()
    {
        connect(m_themeOverlayEdit, &QLineEdit::textEdited, this, [this]()
                { syncGlobalRiceFromUi(); });
        connect(m_radiusFractionSpin, &QDoubleSpinBox::valueChanged, this, [this](double)
                { syncGlobalRiceFromUi(); });
        connect(m_radiusFixedCheck, &QCheckBox::toggled, this, [this](bool)
                { syncGlobalRiceFromUi(); });
        connect(m_radiusPxSpin, &QSpinBox::valueChanged, this, [this](int)
                { syncGlobalRiceFromUi(); });
        connect(m_startAngleSpin, &QDoubleSpinBox::valueChanged, this, [this](double)
                { syncGlobalRiceFromUi(); });
        connect(m_deadzoneFractionSpin, &QDoubleSpinBox::valueChanged, this, [this](double)
                { syncGlobalRiceFromUi(); });
        connect(m_deadzoneFixedCheck, &QCheckBox::toggled, this, [this](bool)
                { syncGlobalRiceFromUi(); });
        connect(m_deadzonePxSpin, &QSpinBox::valueChanged, this, [this](int)
                { syncGlobalRiceFromUi(); });
        connect(m_mouseOpenOffsetXSpin, &QDoubleSpinBox::valueChanged, this, [this](double)
                { syncGlobalRiceFromUi(); });
        connect(m_mouseOpenOffsetYSpin, &QDoubleSpinBox::valueChanged, this, [this](double)
                { syncGlobalRiceFromUi(); });
    };
    bindGlobalRice();

    connect(m_browseThemeOverlayButton, &QPushButton::clicked, this, [this]()
            {
                const QDir configDir = QFileInfo(App::instance().configPath()).absoluteDir();
                const QString themesDir = configDir.filePath(QStringLiteral("themes"));
                const QString selected = QFileDialog::getOpenFileName(
                    this,
                    "Select theme overlay",
                    themesDir,
                    "Style sheets (*.qss)");
                if (selected.isEmpty())
                {
                    return;
                }
                const QString relative = QDir::toNativeSeparators(configDir.relativeFilePath(selected));
                if (!relative.startsWith(QStringLiteral("..")))
                {
                    m_themeOverlayEdit->setText(QDir::fromNativeSeparators(relative));
                }
                else
                {
                    m_themeOverlayEdit->setText(selected);
                }
                syncGlobalRiceFromUi();
            });
    connect(m_clearThemeOverlayButton, &QPushButton::clicked, this, [this]()
            {
                m_themeOverlayEdit->clear();
                syncGlobalRiceFromUi();
            });

    const auto bindMenuRice = [this]()
    {
        connect(m_overrideRadiusCheck, &QCheckBox::toggled, this, [this](bool)
                { syncMenuRiceFromUi(); });
        connect(m_menuRadiusFractionSpin, &QDoubleSpinBox::valueChanged, this, [this](double)
                { syncMenuRiceFromUi(); });
        connect(m_menuRadiusFixedCheck, &QCheckBox::toggled, this, [this](bool)
                { syncMenuRiceFromUi(); });
        connect(m_menuRadiusPxSpin, &QSpinBox::valueChanged, this, [this](int)
                { syncMenuRiceFromUi(); });
        connect(m_overrideStartAngleCheck, &QCheckBox::toggled, this, [this](bool)
                { syncMenuRiceFromUi(); });
        connect(m_menuStartAngleSpin, &QDoubleSpinBox::valueChanged, this, [this](double)
                { syncMenuRiceFromUi(); });
        connect(m_overrideDeadzoneCheck, &QCheckBox::toggled, this, [this](bool)
                { syncMenuRiceFromUi(); });
        connect(m_menuDeadzoneFractionSpin, &QDoubleSpinBox::valueChanged, this, [this](double)
                { syncMenuRiceFromUi(); });
        connect(m_menuDeadzoneFixedCheck, &QCheckBox::toggled, this, [this](bool)
                { syncMenuRiceFromUi(); });
        connect(m_menuDeadzonePxSpin, &QSpinBox::valueChanged, this, [this](int)
                { syncMenuRiceFromUi(); });
        connect(m_overrideMouseOpenOffsetCheck, &QCheckBox::toggled, this, [this](bool)
                { syncMenuRiceFromUi(); });
        connect(m_menuMouseOpenOffsetXSpin, &QDoubleSpinBox::valueChanged, this, [this](double)
                { syncMenuRiceFromUi(); });
        connect(m_menuMouseOpenOffsetYSpin, &QDoubleSpinBox::valueChanged, this, [this](double)
                { syncMenuRiceFromUi(); });
    };
    bindMenuRice();

    connect(addSlotButton, &QPushButton::clicked, this, [this]()
            {
                const int menuIndex = currentMenuIndex();
                if (menuIndex < 0)
                {
                    return;
                }
                if (m_actions.empty() || m_slotActionCombo->count() <= 0)
                {
                    QMessageBox::information(this, "No Actions", "Create an action first, then assign it to a menu slot.");
                    return;
                }
                const QString actionId = m_slotActionCombo->currentData().toString();
                if (actionId.isEmpty())
                {
                    return;
                }
                m_menus[menuIndex].addActionId(-1, actionId.toStdString());
                refreshMenuEditor();
                m_slotList->setCurrentRow(m_slotList->count() - 1);
            });
    enableListDragReorder(static_cast<ReorderListWidget *>(m_slotList), [this](int from, int to)
                          {
                              if (m_isRefreshing)
                              {
                                  return;
                              }
                              const int menuIndex = currentMenuIndex();
                              if (menuIndex < 0)
                              {
                                  return;
                              }
                              m_menus[menuIndex].moveActionId(from, to);
                              refreshSlotList();
                              m_slotList->setCurrentRow(to);
                          });
    connect(m_slotList, &QListWidget::currentRowChanged, this, [this](int)
            {
                syncReorderableListRowSelection(m_slotList);
            });

    connect(m_actionNameEdit, &QLineEdit::textEdited, this, [this](const QString &text)
            {
                const int index = currentActionIndex();
                if (index >= 0)
                {
                    m_actions[index].setName(text.toStdString());
                    refreshActionList();
                } });
    connect(m_actionIconEdit, &QLineEdit::textEdited, this, [this](const QString &text)
            {
                const int index = currentActionIndex();
                if (index >= 0)
                {
                    m_actions[index].setIconFilepath(text.toStdString());
                    refreshActionIconPreview();
                } });
    connect(m_browseActionIconButton, &QPushButton::clicked, this, [this]()
            {
                const int index = currentActionIndex();
                if (index < 0)
                {
                    return;
                }

                const QString selectedPath = QFileDialog::getOpenFileName(
                    this,
                    "Choose Action Icon",
                    QString::fromStdString(m_actions[index].iconFilepath()),
                    "Images (*.png *.jpg *.jpeg *.bmp *.gif *.svg *.ico);;All Files (*.*)");
                if (selectedPath.isEmpty())
                {
                    return;
                }

                m_actions[index].setIconFilepath(selectedPath.toStdString());
                m_actionIconEdit->setText(selectedPath);
                refreshActionIconPreview(); });
    connect(m_clearActionIconButton, &QPushButton::clicked, this, [this]()
            {
                const int index = currentActionIndex();
                if (index < 0)
                {
                    return;
                }
                m_actions[index].setIconFilepath("");
                m_actionIconEdit->clear();
                refreshActionIconPreview(); });
    connect(m_actionChannelSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value)
            {
                const int index = currentActionIndex();
                if (index < 0)
                {
                    return;
                }
                m_actions[index].setChannel(static_cast<uint32_t>(value));
                if (value == 0)
                {
                    m_actionChannelHelpLabel->setText(
                        "This action can run at the same time as others.");
                }
                else
                {
                    m_actionChannelHelpLabel->setText(
                        QString("Only one action on channel %1 runs at a time.").arg(value));
                }
                refreshActionList();
            });
    connect(addItemButton, &QPushButton::clicked, this, [this]()
            {
                const int actionIndex = currentActionIndex();
                if (actionIndex < 0)
                {
                    return;
                }

                std::unique_ptr<ActionItem> item;
                const QString typeId = m_newItemTypeCombo->currentData().toString();
                if (typeId == "launch_app")
                {
                    item = std::make_unique<AI_LaunchApp>("calculator", "");
                }
                else if (typeId == "keystroke")
                {
                    item = std::make_unique<AI_Keystroke>('A', 0, 0.0f, false);
                }
                else if (typeId == "mouse_button")
                {
                    item = std::make_unique<AI_MouseButton>(0, 0.0f, false);
                }
                else if (typeId == "mouse_move")
                {
                    item = std::make_unique<AI_MouseMove>(0, 0);
                }
                else if (typeId == "mouse_scroll")
                {
                    item = std::make_unique<AI_MouseScroll>(0, 120, 0.0f, false, 0, 0.05f);
                }
                else if (typeId == "delay")
                {
                    item = std::make_unique<AI_Delay>(0);
                }
                else if (typeId == "menu")
                {
                    item = std::make_unique<AI_Menu>(m_menus.empty() ? "" : m_menus.front().id());
                }
                else if (typeId == "search")
                {
                    item = std::make_unique<AI_Search>();
                }
                else if (typeId == "close")
                {
                    item = std::make_unique<AI_Close>();
                }
                else if (typeId == "nth_recent")
                {
                    item = std::make_unique<AI_NthRecent>(1);
                }
                else if (typeId == "nth_frequent")
                {
                    item = std::make_unique<AI_NthFrequent>(1);
                }
                else if (typeId == "cancel")
                {
                    item = std::make_unique<AI_Cancel>(CancelLevel::MostRecent, 0);
                }
                else if (typeId == "socket")
                {
                    item = std::make_unique<AI_Socket>(
                        Platform::SocketProtocol::Udp, "127.0.0.1:9000", "", "POST");
                }
                else if (typeId == "script")
                {
                    item = std::make_unique<AI_Script>("");
                }
                else
                {
                    return;
                }
                m_actions[actionIndex].addItem(-1, std::move(item));
                refreshActionEditor();
                setCurrentActionItemIndex(m_actions[actionIndex].itemCount() - 1);
            });
    connect(m_launchPresetCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int comboIndex)
            {
                if (m_isRefreshing)
                {
                    return;
                }
                const int actionIndex = currentActionIndex();
                const int itemIndex = currentActionItemIndex();
                auto *item = actionIndex >= 0 ? dynamic_cast<AI_LaunchApp *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
                if (item == nullptr || comboIndex < 0)
                {
                    return;
                }

                item->presetId = m_launchPresetCombo->itemData(comboIndex).toString().toStdString();
                if (item->presetId != "custom")
                {
                    item->customTarget = launchPresetTarget(item->presetId).toStdString();
                }
                refreshActionItemList();
                refreshActionSummary();
                refreshItemDetail(); });
    connect(m_launchCustomPathEdit, &QLineEdit::textEdited, this, [this](const QString &text)
            {
                const int actionIndex = currentActionIndex();
                const int itemIndex = currentActionItemIndex();
                auto *item = actionIndex >= 0 ? dynamic_cast<AI_LaunchApp *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
                if (item != nullptr)
                {
                    item->customTarget = text.toStdString();
                    refreshActionItemList();
                    refreshActionSummary();
                } });
    connect(m_browseLaunchAppButton, &QPushButton::clicked, this, [this]()
            {
                const int actionIndex = currentActionIndex();
                const int itemIndex = currentActionItemIndex();
                auto *item = actionIndex >= 0 ? dynamic_cast<AI_LaunchApp *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
                if (item == nullptr)
                {
                    return;
                }

                const QString selectedPath = QFileDialog::getOpenFileName(
                    this,
                    "Choose App or Script",
                    QString::fromStdString(item->customTarget),
                    "Apps and Scripts (*.exe *.bat *.cmd *.ps1 *.py *.lnk);;All Files (*.*)");
                if (selectedPath.isEmpty())
                {
                    return;
                }

                item->presetId = "custom";
                item->customTarget = selectedPath.toStdString();
                refreshActionItemList();
                refreshActionSummary();
                refreshItemDetail(); });
    connect(m_scriptPathEdit, &QLineEdit::textEdited, this, [this](const QString &text)
            {
                const int actionIndex = currentActionIndex();
                const int itemIndex = currentActionItemIndex();
                auto *item = actionIndex >= 0 ? dynamic_cast<AI_Script *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
                if (item != nullptr)
                {
                    item->filepath = text.toStdString();
                    refreshActionItemList();
                    refreshActionSummary();
                } });
    connect(m_browseScriptButton, &QPushButton::clicked, this, [this]()
            {
                const int actionIndex = currentActionIndex();
                const int itemIndex = currentActionItemIndex();
                auto *item = actionIndex >= 0 ? dynamic_cast<AI_Script *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
                if (item == nullptr)
                {
                    return;
                }

                const QString selectedPath = QFileDialog::getOpenFileName(
                    this,
                    "Choose App or Script",
                    QString::fromStdString(item->filepath),
                    "Apps and Scripts (*.exe *.bat *.cmd *.ps1 *.py *.lnk);;All Files (*.*)");
                if (selectedPath.isEmpty())
                {
                    return;
                }

                item->filepath = selectedPath.toStdString();
                m_scriptPathEdit->setText(selectedPath);
                refreshActionItemList();
                refreshActionSummary(); });
    auto keystrokeEditorChanged = [this]()
    {
        const int actionIndex = currentActionIndex();
        const int itemIndex = currentActionItemIndex();
        auto *item = actionIndex >= 0 ? dynamic_cast<AI_Keystroke *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
        if (item == nullptr)
        {
            return;
        }

        item->modifiers = modifierMask(
            m_keystrokeCtrlCheck->isChecked(),
            m_keystrokeAltCheck->isChecked(),
            m_keystrokeShiftCheck->isChecked(),
            m_keystrokeWinCheck->isChecked());
        item->keycode = m_keystrokeKeyCombo->currentData().toInt();
        item->holdDurationSec = static_cast<float>(m_keystrokeHoldSpin->value());
        item->proceed = m_keystrokeProceedCheck->isChecked();
        refreshActionItemList();
        refreshActionSummary();
    };
    connect(m_keystrokeCtrlCheck, &QCheckBox::toggled, this, [keystrokeEditorChanged](bool) { keystrokeEditorChanged(); });
    connect(m_keystrokeAltCheck, &QCheckBox::toggled, this, [keystrokeEditorChanged](bool) { keystrokeEditorChanged(); });
    connect(m_keystrokeShiftCheck, &QCheckBox::toggled, this, [keystrokeEditorChanged](bool) { keystrokeEditorChanged(); });
    connect(m_keystrokeWinCheck, &QCheckBox::toggled, this, [keystrokeEditorChanged](bool) { keystrokeEditorChanged(); });
    connect(m_keystrokeKeyCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, keystrokeEditorChanged](int)
            {
                if (!m_isRefreshing)
                {
                    keystrokeEditorChanged();
                } });
    connect(m_keystrokeHoldSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [keystrokeEditorChanged](double) { keystrokeEditorChanged(); });
    connect(m_keystrokeProceedCheck, &QCheckBox::toggled, this, [keystrokeEditorChanged](bool) { keystrokeEditorChanged(); });
    connect(m_mouseMoveXSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value)
            {
                if (m_isRefreshing)
                {
                    return;
                }
                const int actionIndex = currentActionIndex();
                const int itemIndex = currentActionItemIndex();
                auto *item = actionIndex >= 0 ? dynamic_cast<AI_MouseMove *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
                if (item != nullptr)
                {
                    item->x = value;
                    refreshActionItemList();
                    refreshActionSummary();
                } });
    connect(m_mouseMoveYSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value)
            {
                if (m_isRefreshing)
                {
                    return;
                }
                const int actionIndex = currentActionIndex();
                const int itemIndex = currentActionItemIndex();
                auto *item = actionIndex >= 0 ? dynamic_cast<AI_MouseMove *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
                if (item != nullptr)
                {
                    item->y = value;
                    refreshActionItemList();
                    refreshActionSummary();
                } });
    auto mouseButtonEditorChanged = [this]()
    {
        if (m_isRefreshing)
        {
            return;
        }
        const int actionIndex = currentActionIndex();
        const int itemIndex = currentActionItemIndex();
        auto *item = actionIndex >= 0 ? dynamic_cast<AI_MouseButton *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
        if (item == nullptr)
        {
            return;
        }
        item->button = m_mouseButtonCombo->currentData().toInt();
        item->modifiers = modifierMask(
            m_mouseButtonCtrlCheck->isChecked(),
            m_mouseButtonAltCheck->isChecked(),
            m_mouseButtonShiftCheck->isChecked(),
            m_mouseButtonWinCheck->isChecked());
        item->holdDurationSec = static_cast<float>(m_mouseButtonHoldSpin->value());
        item->proceed = m_mouseButtonProceedCheck->isChecked();
        refreshActionItemList();
        refreshActionSummary();
    };
    connect(m_mouseButtonCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [mouseButtonEditorChanged](int)
            { mouseButtonEditorChanged(); });
    connect(m_mouseButtonCtrlCheck, &QCheckBox::toggled, this, [mouseButtonEditorChanged](bool)
            { mouseButtonEditorChanged(); });
    connect(m_mouseButtonAltCheck, &QCheckBox::toggled, this, [mouseButtonEditorChanged](bool)
            { mouseButtonEditorChanged(); });
    connect(m_mouseButtonShiftCheck, &QCheckBox::toggled, this, [mouseButtonEditorChanged](bool)
            { mouseButtonEditorChanged(); });
    connect(m_mouseButtonWinCheck, &QCheckBox::toggled, this, [mouseButtonEditorChanged](bool)
            { mouseButtonEditorChanged(); });
    connect(m_mouseButtonHoldSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [mouseButtonEditorChanged](double)
            { mouseButtonEditorChanged(); });
    connect(m_mouseButtonProceedCheck, &QCheckBox::toggled, this, [mouseButtonEditorChanged](bool)
            { mouseButtonEditorChanged(); });
    auto mouseScrollEditorChanged = [this]()
    {
        if (m_isRefreshing)
        {
            return;
        }
        const int actionIndex = currentActionIndex();
        const int itemIndex = currentActionItemIndex();
        auto *item = actionIndex >= 0 ? dynamic_cast<AI_MouseScroll *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
        if (item == nullptr)
        {
            return;
        }
        item->dx = m_mouseScrollDxSpin->value();
        item->dy = m_mouseScrollDySpin->value();
        item->modifiers = modifierMask(
            m_mouseScrollCtrlCheck->isChecked(),
            m_mouseScrollAltCheck->isChecked(),
            m_mouseScrollShiftCheck->isChecked(),
            m_mouseScrollWinCheck->isChecked());
        item->intervalSec = static_cast<float>(m_mouseScrollIntervalSpin->value());
        item->holdDurationSec = static_cast<float>(m_mouseScrollHoldSpin->value());
        item->proceed = m_mouseScrollProceedCheck->isChecked();
        refreshActionItemList();
        refreshActionSummary();
    };
    connect(m_mouseScrollDxSpin, qOverload<int>(&QSpinBox::valueChanged), this, [mouseScrollEditorChanged](int)
            { mouseScrollEditorChanged(); });
    connect(m_mouseScrollDySpin, qOverload<int>(&QSpinBox::valueChanged), this, [mouseScrollEditorChanged](int)
            { mouseScrollEditorChanged(); });
    connect(m_mouseScrollCtrlCheck, &QCheckBox::toggled, this, [mouseScrollEditorChanged](bool)
            { mouseScrollEditorChanged(); });
    connect(m_mouseScrollAltCheck, &QCheckBox::toggled, this, [mouseScrollEditorChanged](bool)
            { mouseScrollEditorChanged(); });
    connect(m_mouseScrollShiftCheck, &QCheckBox::toggled, this, [mouseScrollEditorChanged](bool)
            { mouseScrollEditorChanged(); });
    connect(m_mouseScrollWinCheck, &QCheckBox::toggled, this, [mouseScrollEditorChanged](bool)
            { mouseScrollEditorChanged(); });
    connect(m_mouseScrollIntervalSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [mouseScrollEditorChanged](double)
            { mouseScrollEditorChanged(); });
    connect(m_mouseScrollHoldSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [mouseScrollEditorChanged](double)
            { mouseScrollEditorChanged(); });
    connect(m_mouseScrollProceedCheck, &QCheckBox::toggled, this, [mouseScrollEditorChanged](bool)
            { mouseScrollEditorChanged(); });
    auto cancelEditorChanged = [this]()
    {
        if (m_isRefreshing)
        {
            return;
        }
        const int actionIndex = currentActionIndex();
        const int itemIndex = currentActionItemIndex();
        auto *item = actionIndex >= 0 ? dynamic_cast<AI_Cancel *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
        if (item == nullptr)
        {
            return;
        }
        item->level = static_cast<CancelLevel>(m_cancelLevelCombo->currentData().toInt());
        item->channel = static_cast<uint32_t>(m_cancelChannelSpin->value());
        updateCancelChannelVisibility(item->level);
        if (item->level == CancelLevel::MostRecent)
        {
            m_cancelHelpLabel->setText(
                "Cancels the most recently submitted action on the chosen channel. "
                "Use channel 0 for the most recent action on any channel. "
                "Never cancels the action that contains this item.");
        }
        else if (item->level == CancelLevel::Channel)
        {
            m_cancelHelpLabel->setText("Cancels every cancelable action on the chosen channel.");
        }
        else
        {
            m_cancelHelpLabel->setText("Cancels every cancelable action.");
        }
        refreshActionItemList();
        refreshActionSummary();
    };
    connect(m_cancelLevelCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [cancelEditorChanged](int)
            { cancelEditorChanged(); });
    connect(m_cancelChannelSpin, qOverload<int>(&QSpinBox::valueChanged), this, [cancelEditorChanged](int)
            { cancelEditorChanged(); });
    connect(m_nthSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value)
            {
                if (m_isRefreshing)
                {
                    return;
                }
                const int actionIndex = currentActionIndex();
                const int itemIndex = currentActionItemIndex();
                if (actionIndex < 0 || itemIndex < 0)
                {
                    return;
                }
                if (auto *recent = dynamic_cast<AI_NthRecent *>(m_actions[actionIndex].item(itemIndex)))
                {
                    recent->n = value;
                }
                else if (auto *frequent = dynamic_cast<AI_NthFrequent *>(m_actions[actionIndex].item(itemIndex)))
                {
                    frequent->n = value;
                }
                else
                {
                    return;
                }
                refreshActionItemList();
                refreshActionSummary(); });
    connect(m_resetFrequenciesButton, &QPushButton::clicked, this, [this]()
            {
                const auto answer = QMessageBox::question(
                    this,
                    "Reset Frequencies",
                    "Clear how often each action has been used? Most Frequent ranking will start over. "
                    "The recent-actions list is not affected.",
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No);
                if (answer != QMessageBox::Yes)
                {
                    return;
                }
                App::instance().resetActionFrequencies();
                QMessageBox::information(this, "Frequencies Reset",
                                         "All action launch frequencies have been cleared.");
            });
    auto socketEditorChanged = [this]()
    {
        if (m_isRefreshing)
        {
            return;
        }
        const int actionIndex = currentActionIndex();
        const int itemIndex = currentActionItemIndex();
        auto *item = actionIndex >= 0 ? dynamic_cast<AI_Socket *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
        if (item == nullptr)
        {
            return;
        }
        item->protocol = static_cast<Platform::SocketProtocol>(m_socketProtocolCombo->currentData().toInt());
        item->outputDst = m_socketDestinationEdit->text().trimmed().toStdString();
        item->socketMsg = m_socketMessageEdit->text().toStdString();
        item->httpMethod = m_socketHttpMethodEdit->text().trimmed().toStdString();
        if (item->httpMethod.empty())
        {
            item->httpMethod = "POST";
        }
        const bool isHttp = item->protocol == Platform::SocketProtocol::Http;
        m_socketHttpMethodEdit->setEnabled(isHttp);
        refreshActionItemList();
        refreshActionSummary();
    };
    connect(m_socketProtocolCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [socketEditorChanged](int) { socketEditorChanged(); });
    connect(m_socketDestinationEdit, &QLineEdit::textChanged, this, [socketEditorChanged](const QString &)
            { socketEditorChanged(); });
    connect(m_socketMessageEdit, &QLineEdit::textChanged, this, [socketEditorChanged](const QString &)
            { socketEditorChanged(); });
    connect(m_socketHttpMethodEdit, &QLineEdit::textChanged, this, [socketEditorChanged](const QString &)
            { socketEditorChanged(); });
    auto searchEditorChanged = [this]()
    {
        if (m_isRefreshing)
        {
            return;
        }
        const int actionIndex = currentActionIndex();
        const int itemIndex = currentActionItemIndex();
        auto *item = actionIndex >= 0 ? dynamic_cast<AI_Search *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
        if (item == nullptr)
        {
            return;
        }
        item->config.searchActions = m_searchActionsCheck->isChecked();
        item->config.searchPrograms = m_searchProgramsCheck->isChecked();
        item->config.searchMenus = m_searchMenusCheck->isChecked();
        item->config.webSearch = m_searchWebCheck->isChecked();
        std::string url = m_searchWebUrlEdit->text().trimmed().toStdString();
        if (url.empty())
        {
            url = "https://www.google.com/search?q={query}";
        }
        item->config.webSearchUrl = url;
        m_searchWebUrlEdit->setEnabled(item->config.webSearch);
        refreshActionItemList();
        refreshActionSummary();
    };
    connect(m_searchActionsCheck, &QCheckBox::toggled, this, [searchEditorChanged](bool)
            { searchEditorChanged(); });
    connect(m_searchProgramsCheck, &QCheckBox::toggled, this, [searchEditorChanged](bool)
            { searchEditorChanged(); });
    connect(m_searchMenusCheck, &QCheckBox::toggled, this, [searchEditorChanged](bool)
            { searchEditorChanged(); });
    connect(m_searchWebCheck, &QCheckBox::toggled, this, [searchEditorChanged](bool)
            { searchEditorChanged(); });
    connect(m_searchWebUrlEdit, &QLineEdit::textChanged, this, [searchEditorChanged](const QString &)
            { searchEditorChanged(); });
    connect(m_delaySpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value)
            {
                const int actionIndex = currentActionIndex();
                const int itemIndex = currentActionItemIndex();
                auto *item = actionIndex >= 0 ? dynamic_cast<AI_Delay *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
                if (item != nullptr)
                {
                    item->durationMs = value;
                    refreshActionItemList();
                    refreshActionSummary();
                } });
    connect(m_menuTargetCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int comboIndex)
            {
                if (m_isRefreshing)
                {
                    return;
                }
                const int actionIndex = currentActionIndex();
                const int itemIndex = currentActionItemIndex();
                auto *item = actionIndex >= 0 ? dynamic_cast<AI_Menu *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
                if (item != nullptr && comboIndex >= 0)
                {
                    item->menuId = m_menuTargetCombo->itemData(comboIndex).toString().toStdString();
                    refreshActionItemList();
                    refreshActionSummary();
                } });

    m_editorStack->setCurrentWidget(m_emptyEditor);
    m_itemDetailStack->setCurrentWidget(m_itemNonePage);
}

void SettingsWindow::updateKeystrokeButtonText()
{
    int idx = currentMenuIndex();
    if (idx < 0)
    {
        return;
    }
    int mod = m_menus[idx].triggerMod();
    int vk = m_menus[idx].triggerVk();

    QString mods;
    if (mod & 0x0002)
    {
        mods += "Ctrl + ";
    }
    if (mod & 0x0008)
    {
        mods += "Win + ";
    }
    if (mod & 0x0001)
    {
        mods += "Alt + ";
    }
    if (mod & 0x0004)
    {
        mods += "Shift + ";
    }

    if (mod == 0 && vk == 0)
    {
        m_keystrokeRecordButton->setText("Unassigned");
    }
    else
    {
        m_keystrokeRecordButton->setText(mods + keyDisplayName(vk));
    }
}

void SettingsWindow::updateCancelChannelVisibility(CancelLevel level)
{
    const bool needsChannel = level == CancelLevel::MostRecent || level == CancelLevel::Channel;
    m_cancelChannelSpin->setVisible(needsChannel);
    if (auto *form = qobject_cast<QFormLayout *>(m_itemCancelPage->layout()))
    {
        if (QWidget *label = form->labelForField(m_cancelChannelSpin))
        {
            label->setVisible(needsChannel);
        }
    }
}

bool SettingsWindow::eventFilter(QObject *obj, QEvent *event)
{
    // Clicking an action-item header selects that row so its open dropdown
    // receives the shared detail editor.
    if (event->type() == QEvent::MouseButtonPress && obj != nullptr
        && obj->property("actionItemIndex").isValid())
    {
        const int itemIndex = obj->property("actionItemIndex").toInt();
        if (itemIndex >= 0 && itemIndex < actionItemRowCount())
        {
            setCurrentActionItemIndex(itemIndex);
        }
    }

    // Trigger recording uses WH_KEYBOARD_LL (see beginTriggerCapture). Keep a
    // Qt fallback for Escape / rare cases where the hook is unavailable.
    if (m_isRecordingKeystroke && event->type() == QEvent::KeyPress)
    {
        QKeyEvent *keyEvent = static_cast<QKeyEvent *>(event);
        int key = keyEvent->key();

        if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta ||
            key == Qt::Key_Super_L || key == Qt::Key_Super_R ||
            key == Qt::Key_AltGr || key == Qt::Key_Menu)
        {
            return true;
        }

        if (key == Qt::Key_Escape)
        {
            finishTriggerRecording(0, 0);
            return true;
        }

        const int newVk = static_cast<int>(keyEvent->nativeVirtualKey());
        int newMod = 0;
        Qt::KeyboardModifiers modifiers = keyEvent->modifiers();
        if (modifiers & Qt::ControlModifier)
            newMod |= 0x0002;
        if (modifiers & Qt::AltModifier)
            newMod |= 0x0001;
        if (modifiers & Qt::ShiftModifier)
            newMod |= 0x0004;
        if (modifiers & Qt::MetaModifier)
            newMod |= 0x0008;

        finishTriggerRecording(newMod, newVk);
        return true;
    }
    return QWidget::eventFilter(obj, event);
}

void SettingsWindow::finishTriggerRecording(int newMod, int newVk)
{
    if (!m_isRecordingKeystroke)
    {
        return;
    }

    m_isRecordingKeystroke = false;
    if (m_keystrokeRecordButton != nullptr)
    {
        m_keystrokeRecordButton->releaseKeyboard();
    }
    App::instance().endTriggerCapture();

    if (newVk == 0 && newMod == 0)
    {
        updateKeystrokeButtonText();
        return;
    }

    const int idx = currentMenuIndex();
    if (idx < 0)
    {
        updateKeystrokeButtonText();
        return;
    }

    QString conflictMenuName;
    for (int i = 0; i < static_cast<int>(m_menus.size()); ++i)
    {
        if (i == idx)
        {
            continue;
        }
        if (m_menus[i].triggerVk() == newVk && m_menus[i].triggerMod() == newMod && newVk != 0)
        {
            conflictMenuName = QString::fromStdString(m_menus[i].name());
            break;
        }
    }

    if (!conflictMenuName.isEmpty())
    {
        QMessageBox::warning(
            this,
            "Keystroke Already Used",
            QString("That keystroke is already assigned to \"%1\". "
                    "Clear the other menu's keystroke first, or choose a different combination.")
                .arg(conflictMenuName));
        updateKeystrokeButtonText();
        return;
    }

    m_menus[idx].setTriggerVk(newVk);
    m_menus[idx].setTriggerMod(newMod);
    // Win-reserved chords need the LL hook path; nudge the toggle on for Win+*.
    if ((newMod & 0x0008) != 0 && m_useLowLevelHookCheck != nullptr)
    {
        const QSignalBlocker hookBlocker(m_useLowLevelHookCheck);
        m_menus[idx].setUseLowLevelHook(true);
        m_useLowLevelHookCheck->setChecked(true);
    }

    updateKeystrokeButtonText();
}

void SettingsWindow::closeEvent(QCloseEvent *event)
{
    if (m_isRecordingKeystroke)
    {
        m_isRecordingKeystroke = false;
        if (m_keystrokeRecordButton != nullptr)
        {
            m_keystrokeRecordButton->releaseKeyboard();
        }
        App::instance().endTriggerCapture();
        updateKeystrokeButtonText();
    }

    QWidget::closeEvent(event);
    emit windowClosed();
}

void SettingsWindow::loadWorkingCopy(const AppConfig &appConfig, const std::vector<Action> &actions, const std::vector<Menu> &menus)
{
    m_appConfig = appConfig;
    m_actions = actions;
    m_menus = menus;

    if (m_darkModeCheck) {
        m_darkModeCheck->setChecked(m_appConfig.darkMode);
        m_darkModeCheck->setText(m_appConfig.darkMode ? "Light Mode" : "Dark Mode");
    }
    if (m_startInTrayCheck != nullptr)
    {
        m_startInTrayCheck->setChecked(m_appConfig.startInTray);
    }
    if (m_gameMouseCaptureCombo != nullptr)
    {
        const int want = static_cast<int>(m_appConfig.gameMouseCapture);
        int index = m_gameMouseCaptureCombo->findData(want);
        if (index < 0)
        {
            index = 0;
        }
        m_gameMouseCaptureCombo->setCurrentIndex(index);
    }
    refreshGlobalRiceEditor();

    m_selectionKind = SelectionKind::None;
    
    updateKeystrokeButtonText();
    
    refreshLists();

    if (!m_menus.empty())
    {
        setSelectedMenu(0);
    }
    else if (!m_actions.empty())
    {
        setSelectedAction(0);
    }
    else
    {
        refreshEditors();
    }
}

void SettingsWindow::exportWorkingCopy(AppConfig &appConfig, std::vector<Action> &actions, std::vector<Menu> &menus) const
{
    appConfig = m_appConfig;
    if (m_darkModeCheck) {
        appConfig.darkMode = m_darkModeCheck->isChecked();
    }
    if (m_startInTrayCheck != nullptr)
    {
        appConfig.startInTray = m_startInTrayCheck->isChecked();
    }
    if (m_gameMouseCaptureCombo != nullptr)
    {
        appConfig.gameMouseCapture = static_cast<GameMouseCaptureMode>(
            m_gameMouseCaptureCombo->currentData().toInt());
    }
    appConfig.themeOverlayPath = m_themeOverlayEdit != nullptr
        ? m_themeOverlayEdit->text().trimmed()
        : m_appConfig.themeOverlayPath;
    appConfig.rice = riceFromGlobalUi();
    actions = m_actions;
    menus = m_menus;
}

void SettingsWindow::refreshLists()
{
    refreshMenuList();
    refreshActionList();
}

void SettingsWindow::refreshMenuList()
{
    QSignalBlocker blocker(m_menuList);
    const int selected = currentMenuIndex();
    m_menuList->clear();
    for (const Menu &menu : m_menus)
    {
        m_menuList->addItem(QString::fromStdString(menu.name()));
    }
    applyMenuListFilter();
    if (selected >= 0 && selected < m_menuList->count())
    {
        m_menuList->setCurrentRow(selected);
    }
}

void SettingsWindow::refreshActionList()
{
    QSignalBlocker blocker(m_actionList);
    const int selected = currentActionIndex();
    m_actionList->clear();
    for (const Action &action : m_actions)
    {
        QString label = QString::fromStdString(action.name());
        if (action.channel() != 0)
        {
            label += QString(" · ch %1").arg(action.channel());
        }
        m_actionList->addItem(label);
    }
    applyActionListFilter();
    if (selected >= 0 && selected < m_actionList->count())
    {
        m_actionList->setCurrentRow(selected);
    }
}

void SettingsWindow::applyMenuListFilter()
{
    if (m_menuList == nullptr)
    {
        return;
    }

    const QString needle = m_menuSearchEdit != nullptr
                               ? m_menuSearchEdit->text().trimmed()
                               : QString();
    for (int row = 0; row < m_menuList->count(); ++row)
    {
        QListWidgetItem *item = m_menuList->item(row);
        if (item == nullptr)
        {
            continue;
        }
        const bool match = needle.isEmpty() || item->text().contains(needle, Qt::CaseInsensitive);
        item->setHidden(!match);
    }
}

void SettingsWindow::applyActionListFilter()
{
    if (m_actionList == nullptr)
    {
        return;
    }

    const QString needle = m_actionSearchEdit != nullptr
                               ? m_actionSearchEdit->text().trimmed()
                               : QString();
    for (int row = 0; row < m_actionList->count(); ++row)
    {
        QListWidgetItem *item = m_actionList->item(row);
        if (item == nullptr)
        {
            continue;
        }
        const bool match = needle.isEmpty() || item->text().contains(needle, Qt::CaseInsensitive);
        item->setHidden(!match);
    }
}

void SettingsWindow::refreshEditors()
{
    if (m_selectionKind == SelectionKind::Menu && currentMenuIndex() >= 0)
    {
        m_editorStack->setCurrentWidget(m_menuEditor);
        refreshMenuEditor();
        return;
    }

    if (m_selectionKind == SelectionKind::Action && currentActionIndex() >= 0)
    {
        m_editorStack->setCurrentWidget(m_actionEditor);
        refreshActionEditor();
        return;
    }

    m_editorStack->setCurrentWidget(m_emptyEditor);
}

RiceSettings SettingsWindow::riceFromGlobalUi() const
{
    RiceSettings rice;
    if (m_radiusFractionSpin != nullptr)
    {
        rice.buttonRadiusFraction = m_radiusFractionSpin->value() / 100.0;
    }
    if (m_radiusFixedCheck != nullptr && m_radiusFixedCheck->isChecked() && m_radiusPxSpin != nullptr)
    {
        rice.buttonRadiusPx = m_radiusPxSpin->value();
    }
    if (m_startAngleSpin != nullptr)
    {
        rice.startAngleDegrees = m_startAngleSpin->value();
    }
    if (m_deadzoneFractionSpin != nullptr)
    {
        rice.innerDeadzoneFraction = m_deadzoneFractionSpin->value() / 100.0;
    }
    if (m_deadzoneFixedCheck != nullptr && m_deadzoneFixedCheck->isChecked() && m_deadzonePxSpin != nullptr)
    {
        rice.innerDeadzonePx = m_deadzonePxSpin->value();
    }
    if (m_mouseOpenOffsetXSpin != nullptr)
    {
        rice.mouseOpenOffsetXFraction = m_mouseOpenOffsetXSpin->value() / 100.0;
    }
    if (m_mouseOpenOffsetYSpin != nullptr)
    {
        rice.mouseOpenOffsetYFraction = m_mouseOpenOffsetYSpin->value() / 100.0;
    }
    return rice;
}

RiceOverrides SettingsWindow::riceOverridesFromMenuUi() const
{
    RiceOverrides overrides;
    if (m_overrideRadiusCheck != nullptr && m_overrideRadiusCheck->isChecked())
    {
        overrides.buttonRadiusFraction = m_menuRadiusFractionSpin->value() / 100.0;
        if (m_menuRadiusFixedCheck != nullptr && m_menuRadiusFixedCheck->isChecked())
        {
            overrides.buttonRadiusPx = m_menuRadiusPxSpin->value();
        }
    }
    if (m_overrideStartAngleCheck != nullptr && m_overrideStartAngleCheck->isChecked())
    {
        overrides.startAngleDegrees = m_menuStartAngleSpin->value();
    }
    if (m_overrideDeadzoneCheck != nullptr && m_overrideDeadzoneCheck->isChecked())
    {
        overrides.innerDeadzoneFraction = m_menuDeadzoneFractionSpin->value() / 100.0;
        if (m_menuDeadzoneFixedCheck != nullptr && m_menuDeadzoneFixedCheck->isChecked())
        {
            overrides.innerDeadzonePx = m_menuDeadzonePxSpin->value();
        }
    }
    if (m_overrideMouseOpenOffsetCheck != nullptr && m_overrideMouseOpenOffsetCheck->isChecked())
    {
        overrides.mouseOpenOffsetXFraction = m_menuMouseOpenOffsetXSpin->value() / 100.0;
        overrides.mouseOpenOffsetYFraction = m_menuMouseOpenOffsetYSpin->value() / 100.0;
    }
    return overrides;
}

void SettingsWindow::updateRiceControlEnabledState()
{
    const bool radiusFixed = m_radiusFixedCheck != nullptr && m_radiusFixedCheck->isChecked();
    if (m_radiusFractionSpin != nullptr)
    {
        m_radiusFractionSpin->setEnabled(!radiusFixed);
    }
    if (m_radiusPxSpin != nullptr)
    {
        m_radiusPxSpin->setEnabled(radiusFixed);
    }

    const bool deadzoneFixed = m_deadzoneFixedCheck != nullptr && m_deadzoneFixedCheck->isChecked();
    if (m_deadzoneFractionSpin != nullptr)
    {
        m_deadzoneFractionSpin->setEnabled(!deadzoneFixed);
    }
    if (m_deadzonePxSpin != nullptr)
    {
        m_deadzonePxSpin->setEnabled(deadzoneFixed);
    }

    const bool overrideRadius = m_overrideRadiusCheck != nullptr && m_overrideRadiusCheck->isChecked();
    const bool menuRadiusFixed = m_menuRadiusFixedCheck != nullptr && m_menuRadiusFixedCheck->isChecked();
    if (m_menuRadiusFractionSpin != nullptr)
    {
        m_menuRadiusFractionSpin->setEnabled(overrideRadius && !menuRadiusFixed);
    }
    if (m_menuRadiusFixedCheck != nullptr)
    {
        m_menuRadiusFixedCheck->setEnabled(overrideRadius);
    }
    if (m_menuRadiusPxSpin != nullptr)
    {
        m_menuRadiusPxSpin->setEnabled(overrideRadius && menuRadiusFixed);
    }

    const bool overrideAngle = m_overrideStartAngleCheck != nullptr && m_overrideStartAngleCheck->isChecked();
    if (m_menuStartAngleSpin != nullptr)
    {
        m_menuStartAngleSpin->setEnabled(overrideAngle);
    }

    const bool overrideDeadzone = m_overrideDeadzoneCheck != nullptr && m_overrideDeadzoneCheck->isChecked();
    const bool menuDeadzoneFixed = m_menuDeadzoneFixedCheck != nullptr && m_menuDeadzoneFixedCheck->isChecked();
    if (m_menuDeadzoneFractionSpin != nullptr)
    {
        m_menuDeadzoneFractionSpin->setEnabled(overrideDeadzone && !menuDeadzoneFixed);
    }
    if (m_menuDeadzoneFixedCheck != nullptr)
    {
        m_menuDeadzoneFixedCheck->setEnabled(overrideDeadzone);
    }
    if (m_menuDeadzonePxSpin != nullptr)
    {
        m_menuDeadzonePxSpin->setEnabled(overrideDeadzone && menuDeadzoneFixed);
    }

    const bool overrideMouse = m_overrideMouseOpenOffsetCheck != nullptr
        && m_overrideMouseOpenOffsetCheck->isChecked();
    if (m_menuMouseOpenOffsetXSpin != nullptr)
    {
        m_menuMouseOpenOffsetXSpin->setEnabled(overrideMouse);
    }
    if (m_menuMouseOpenOffsetYSpin != nullptr)
    {
        m_menuMouseOpenOffsetYSpin->setEnabled(overrideMouse);
    }
}

void SettingsWindow::syncGlobalRiceFromUi()
{
    if (m_isRefreshing)
    {
        return;
    }
    m_appConfig.themeOverlayPath = m_themeOverlayEdit != nullptr
        ? m_themeOverlayEdit->text().trimmed()
        : m_appConfig.themeOverlayPath;
    m_appConfig.rice = riceFromGlobalUi();
    updateRiceControlEnabledState();
}

void SettingsWindow::syncMenuRiceFromUi()
{
    if (m_isRefreshing)
    {
        return;
    }
    const int index = currentMenuIndex();
    if (index >= 0)
    {
        m_menus[index].setRice(riceOverridesFromMenuUi());
    }
    updateRiceControlEnabledState();
}

void SettingsWindow::refreshGlobalRiceEditor()
{
    m_isRefreshing = true;
    const QSignalBlocker overlayBlocker(m_themeOverlayEdit);
    const QSignalBlocker radiusFractionBlocker(m_radiusFractionSpin);
    const QSignalBlocker radiusFixedBlocker(m_radiusFixedCheck);
    const QSignalBlocker radiusPxBlocker(m_radiusPxSpin);
    const QSignalBlocker angleBlocker(m_startAngleSpin);
    const QSignalBlocker deadzoneFractionBlocker(m_deadzoneFractionSpin);
    const QSignalBlocker deadzoneFixedBlocker(m_deadzoneFixedCheck);
    const QSignalBlocker deadzonePxBlocker(m_deadzonePxSpin);
    const QSignalBlocker mouseOpenXBlocker(m_mouseOpenOffsetXSpin);
    const QSignalBlocker mouseOpenYBlocker(m_mouseOpenOffsetYSpin);

    if (m_themeOverlayEdit != nullptr)
    {
        m_themeOverlayEdit->setText(m_appConfig.themeOverlayPath);
    }
    const RiceSettings &rice = m_appConfig.rice;
    if (m_radiusFractionSpin != nullptr)
    {
        m_radiusFractionSpin->setValue(rice.buttonRadiusFraction * 100.0);
    }
    if (m_radiusFixedCheck != nullptr)
    {
        m_radiusFixedCheck->setChecked(rice.buttonRadiusPx.has_value());
    }
    if (m_radiusPxSpin != nullptr)
    {
        m_radiusPxSpin->setValue(rice.buttonRadiusPx.value_or(220));
    }
    if (m_startAngleSpin != nullptr)
    {
        m_startAngleSpin->setValue(rice.startAngleDegrees);
    }
    if (m_deadzoneFractionSpin != nullptr)
    {
        m_deadzoneFractionSpin->setValue(rice.innerDeadzoneFraction * 100.0);
    }
    if (m_deadzoneFixedCheck != nullptr)
    {
        m_deadzoneFixedCheck->setChecked(rice.innerDeadzonePx.has_value());
    }
    if (m_deadzonePxSpin != nullptr)
    {
        m_deadzonePxSpin->setValue(rice.innerDeadzonePx.value_or(0));
    }
    if (m_mouseOpenOffsetXSpin != nullptr)
    {
        m_mouseOpenOffsetXSpin->setValue(rice.mouseOpenOffsetXFraction * 100.0);
    }
    if (m_mouseOpenOffsetYSpin != nullptr)
    {
        m_mouseOpenOffsetYSpin->setValue(rice.mouseOpenOffsetYFraction * 100.0);
    }
    m_isRefreshing = false;
    updateRiceControlEnabledState();
}

void SettingsWindow::refreshMenuRiceEditor()
{
    const int index = currentMenuIndex();
    if (index < 0)
    {
        return;
    }

    m_isRefreshing = true;
    const QSignalBlocker overrideRadiusBlocker(m_overrideRadiusCheck);
    const QSignalBlocker menuRadiusFractionBlocker(m_menuRadiusFractionSpin);
    const QSignalBlocker menuRadiusFixedBlocker(m_menuRadiusFixedCheck);
    const QSignalBlocker menuRadiusPxBlocker(m_menuRadiusPxSpin);
    const QSignalBlocker overrideAngleBlocker(m_overrideStartAngleCheck);
    const QSignalBlocker menuAngleBlocker(m_menuStartAngleSpin);
    const QSignalBlocker overrideDeadzoneBlocker(m_overrideDeadzoneCheck);
    const QSignalBlocker menuDeadzoneFractionBlocker(m_menuDeadzoneFractionSpin);
    const QSignalBlocker menuDeadzoneFixedBlocker(m_menuDeadzoneFixedCheck);
    const QSignalBlocker menuDeadzonePxBlocker(m_menuDeadzonePxSpin);
    const QSignalBlocker overrideMouseBlocker(m_overrideMouseOpenOffsetCheck);
    const QSignalBlocker menuMouseXBlocker(m_menuMouseOpenOffsetXSpin);
    const QSignalBlocker menuMouseYBlocker(m_menuMouseOpenOffsetYSpin);

    const RiceOverrides &overrides = m_menus[index].rice();
    const bool radiusOverridden = overrides.buttonRadiusFraction.has_value()
        || overrides.buttonRadiusPx.has_value();
    const bool deadzoneOverridden = overrides.innerDeadzoneFraction.has_value()
        || overrides.innerDeadzonePx.has_value();

    m_overrideRadiusCheck->setChecked(radiusOverridden);
    m_menuRadiusFractionSpin->setValue(
        overrides.buttonRadiusFraction.value_or(m_appConfig.rice.buttonRadiusFraction) * 100.0);
    m_menuRadiusFixedCheck->setChecked(overrides.buttonRadiusPx.has_value());
    m_menuRadiusPxSpin->setValue(overrides.buttonRadiusPx.value_or(220));

    m_overrideStartAngleCheck->setChecked(overrides.startAngleDegrees.has_value());
    m_menuStartAngleSpin->setValue(
        overrides.startAngleDegrees.value_or(m_appConfig.rice.startAngleDegrees));

    m_overrideDeadzoneCheck->setChecked(deadzoneOverridden);
    m_menuDeadzoneFractionSpin->setValue(
        overrides.innerDeadzoneFraction.value_or(m_appConfig.rice.innerDeadzoneFraction) * 100.0);
    m_menuDeadzoneFixedCheck->setChecked(overrides.innerDeadzonePx.has_value());
    m_menuDeadzonePxSpin->setValue(overrides.innerDeadzonePx.value_or(0));

    const bool mouseOverridden = overrides.mouseOpenOffsetXFraction.has_value()
        || overrides.mouseOpenOffsetYFraction.has_value();
    m_overrideMouseOpenOffsetCheck->setChecked(mouseOverridden);
    m_menuMouseOpenOffsetXSpin->setValue(
        overrides.mouseOpenOffsetXFraction.value_or(m_appConfig.rice.mouseOpenOffsetXFraction) * 100.0);
    m_menuMouseOpenOffsetYSpin->setValue(
        overrides.mouseOpenOffsetYFraction.value_or(m_appConfig.rice.mouseOpenOffsetYFraction) * 100.0);

    m_isRefreshing = false;
    updateRiceControlEnabledState();
}

void SettingsWindow::refreshMenuEditor()
{
    const int index = currentMenuIndex();
    if (index < 0)
    {
        return;
    }

    const QSignalBlocker nameBlocker(m_menuNameEdit);
    const QSignalBlocker hookBlocker(m_useLowLevelHookCheck);
    const QSignalBlocker releaseBlocker(m_executeOnReleaseCheck);
    const QSignalBlocker exitBlocker(m_exitOnActionCheck);
    const QSignalBlocker centerMouseBlocker(m_centerMouseOnOpenCheck);
    const QSignalBlocker restoreMouseBlocker(m_restoreMouseOnCloseCheck);
    const QSignalBlocker deferBlocker(m_deferUntilExitCheck);
    m_menuNameEdit->setText(QString::fromStdString(m_menus[index].name()));
    m_useLowLevelHookCheck->setChecked(m_menus[index].useLowLevelHook());
    m_executeOnReleaseCheck->setChecked(m_menus[index].executeOnRelease());
    m_exitOnActionCheck->setChecked(m_menus[index].exitOnAction());
    m_centerMouseOnOpenCheck->setChecked(m_menus[index].centerMouseOnOpen());
    m_restoreMouseOnCloseCheck->setChecked(m_menus[index].restoreMouseOnClose());
    m_deferUntilExitCheck->setChecked(m_menus[index].deferUntilExit());
    refreshMenuRiceEditor();

    updateKeystrokeButtonText();
    refreshSlotList();
    refreshSlotActionCombo();
}

void SettingsWindow::refreshActionEditor()
{
    const int index = currentActionIndex();
    if (index < 0)
    {
        return;
    }

    const QSignalBlocker nameBlocker(m_actionNameEdit);
    const QSignalBlocker iconBlocker(m_actionIconEdit);
    const QSignalBlocker channelBlocker(m_actionChannelSpin);
    m_actionNameEdit->setText(QString::fromStdString(m_actions[index].name()));
    m_actionIconEdit->setText(QString::fromStdString(m_actions[index].iconFilepath()));
    refreshActionIconPreview();
    const int channel = static_cast<int>(m_actions[index].channel());
    m_actionChannelSpin->setValue(channel);
    if (channel == 0)
    {
        m_actionChannelHelpLabel->setText(
            "This action can run at the same time as others.");
    }
    else
    {
        m_actionChannelHelpLabel->setText(
            QString("Only one action on channel %1 runs at a time.").arg(channel));
    }
    refreshActionItemList();
    refreshActionSummary();
    refreshItemDetail();
    syncActionItemExpansion();
}

void SettingsWindow::refreshSlotList()
{
    const int menuIndex = currentMenuIndex();
    if (menuIndex < 0)
    {
        return;
    }

    QSignalBlocker blocker(m_slotList);
    const int selected = m_slotList->currentRow();
    m_slotList->clear();
    const std::vector<std::string> &actionIds = m_menus[menuIndex].actionIds();
    const int count = static_cast<int>(actionIds.size());
    for (int slotIndex = 0; slotIndex < count; ++slotIndex)
    {
        const std::string &actionId = actionIds[slotIndex];
        QString label = QStringLiteral("Missing Action");
        for (const Action &action : m_actions)
        {
            if (action.id() == actionId)
            {
                label = QString::fromStdString(action.name());
                break;
            }
        }

        auto *listItem = new QListWidgetItem(m_slotList);
        listItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
        listItem->setData(Qt::UserRole, QString::fromStdString(actionId));
        ReorderableListRow row = makeReorderableListRow(m_slotList, label, true);
        row.moveUpButton->setEnabled(slotIndex > 0);
        row.moveDownButton->setEnabled(slotIndex + 1 < count);
        listItem->setSizeHint(QSize(row.widget->sizeHint().width(), row.widget->height()));
        m_slotList->setItemWidget(listItem, row.widget);

        connect(row.moveUpButton, &QToolButton::clicked, this, [this, slotIndex]()
                {
                    const int menuIndex = currentMenuIndex();
                    if (menuIndex < 0 || slotIndex <= 0)
                    {
                        return;
                    }
                    m_menus[menuIndex].moveActionId(slotIndex, slotIndex - 1);
                    refreshMenuEditor();
                    m_slotList->setCurrentRow(slotIndex - 1);
                });
        connect(row.moveDownButton, &QToolButton::clicked, this, [this, slotIndex, count]()
                {
                    const int menuIndex = currentMenuIndex();
                    if (menuIndex < 0 || slotIndex < 0 || slotIndex + 1 >= count)
                    {
                        return;
                    }
                    m_menus[menuIndex].moveActionId(slotIndex, slotIndex + 1);
                    refreshMenuEditor();
                    m_slotList->setCurrentRow(slotIndex + 1);
                });
        connect(row.openButton, &QToolButton::clicked, this, [this, actionId]()
                {
                    if (m_actionSearchEdit != nullptr && !m_actionSearchEdit->text().isEmpty())
                    {
                        m_actionSearchEdit->clear();
                    }
                    for (int actionIndex = 0; actionIndex < static_cast<int>(m_actions.size()); ++actionIndex)
                    {
                        if (m_actions[actionIndex].id() == actionId)
                        {
                            setSelectedAction(actionIndex);
                            return;
                        }
                    }
                });
        connect(row.removeButton, &QToolButton::clicked, this, [this, slotIndex]()
                {
                    const int menuIndex = currentMenuIndex();
                    if (menuIndex < 0 || slotIndex < 0)
                    {
                        return;
                    }
                    m_menus[menuIndex].removeAction(slotIndex);
                    refreshMenuEditor();
                });
    }
    if (selected >= 0 && selected < m_slotList->count())
    {
        m_slotList->setCurrentRow(selected);
    }
    else if (m_slotList->count() > 0)
    {
        m_slotList->setCurrentRow(0);
    }
    syncReorderableListRowSelection(m_slotList);
}

void SettingsWindow::remapExpandedActionItems(int from, int to)
{
    if (from == to)
    {
        return;
    }

    QSet<int> remapped;
    if (to < 0)
    {
        // Removal at `from`.
        for (int index : m_expandedActionItemIndices)
        {
            if (index == from)
            {
                continue;
            }
            remapped.insert(index > from ? index - 1 : index);
        }
    }
    else
    {
        for (int index : m_expandedActionItemIndices)
        {
            if (index == from)
            {
                remapped.insert(to);
            }
            else if (from < to && index > from && index <= to)
            {
                remapped.insert(index - 1);
            }
            else if (to < from && index >= to && index < from)
            {
                remapped.insert(index + 1);
            }
            else
            {
                remapped.insert(index);
            }
        }
    }
    m_expandedActionItemIndices = remapped;
}

int SettingsWindow::actionItemRowCount() const
{
    if (m_actionItemListLayout == nullptr)
    {
        return 0;
    }
    return m_actionItemListLayout->count();
}

QWidget *SettingsWindow::actionItemRowWidget(int index) const
{
    if (m_actionItemListLayout == nullptr || index < 0 || index >= actionItemRowCount())
    {
        return nullptr;
    }
    QLayoutItem *item = m_actionItemListLayout->itemAt(index);
    return item != nullptr ? item->widget() : nullptr;
}

void SettingsWindow::ensureActionItemRowVisible(int index)
{
    if (m_actionItemScroll == nullptr || actionItemRowWidget(index) == nullptr)
    {
        return;
    }
    // Wait for the expanded detail host to finish laying out first.
    QTimer::singleShot(0, this, [this, index]()
                       {
                           QWidget *row = actionItemRowWidget(index);
                           if (row == nullptr || m_actionItemScroll == nullptr)
                           {
                               return;
                           }
                           if (m_actionItemListHost != nullptr)
                           {
                               m_actionItemListHost->updateGeometry();
                           }
                           // Prefer keeping the detail editors in view without yanking
                           // the header (and the whole list) back to the top.
                           if (auto *detailHost =
                                   row->findChild<QWidget *>(QStringLiteral("actionItemDetailHost"));
                               detailHost != nullptr && detailHost->isVisible())
                           {
                               m_actionItemScroll->ensureWidgetVisible(detailHost, 12, 24);
                           }
                           else
                           {
                               m_actionItemScroll->ensureWidgetVisible(row, 12, 12);
                           }
                       });
}

void SettingsWindow::syncActionItemRowSelection()
{
    const int current = m_currentActionItemIndex;
    for (int row = 0; row < actionItemRowCount(); ++row)
    {
        QWidget *rowWidget = actionItemRowWidget(row);
        if (rowWidget == nullptr)
        {
            continue;
        }
        const bool selected = row == current;
        if (rowWidget->property("selected").toBool() == selected)
        {
            continue;
        }
        rowWidget->setProperty("selected", selected);
        rowWidget->style()->unpolish(rowWidget);
        rowWidget->style()->polish(rowWidget);
        rowWidget->update();
    }
}

void SettingsWindow::setCurrentActionItemIndex(int index)
{
    if (index < 0 || index >= actionItemRowCount())
    {
        if (actionItemRowCount() <= 0)
        {
            m_currentActionItemIndex = -1;
            syncActionItemRowSelection();
            syncActionItemExpansion();
        }
        return;
    }
    if (m_currentActionItemIndex == index)
    {
        syncActionItemRowSelection();
        syncActionItemExpansion();
        return;
    }
    m_currentActionItemIndex = index;
    syncActionItemRowSelection();
    syncActionItemExpansion();
}

void SettingsWindow::syncActionItemExpansion(bool scrollToActive)
{
    if (m_actionItemListLayout == nullptr)
    {
        return;
    }

    // Brief layout changes can clamp scroll to 0 without restoring position.
    const int savedScroll =
        (m_actionItemScroll != nullptr && m_actionItemScroll->verticalScrollBar() != nullptr)
            ? m_actionItemScroll->verticalScrollBar()->value()
            : 0;

    {
        QSet<int> valid;
        for (int index : m_expandedActionItemIndices)
        {
            if (index >= 0 && index < actionItemRowCount())
            {
                valid.insert(index);
            }
        }
        m_expandedActionItemIndices = valid;
    }

    const int current = m_currentActionItemIndex;
    int scrollRow = -1;
    if (current >= 0 && m_expandedActionItemIndices.contains(current))
    {
        scrollRow = current;
    }
    else
    {
        for (int row = 0; row < actionItemRowCount(); ++row)
        {
            if (m_expandedActionItemIndices.contains(row))
            {
                scrollRow = row;
                break;
            }
        }
    }

    for (int row = 0; row < actionItemRowCount(); ++row)
    {
        QWidget *rowWidget = actionItemRowWidget(row);
        if (rowWidget == nullptr)
        {
            continue;
        }

        auto *expandToggle = rowWidget->findChild<QToolButton *>(QStringLiteral("actionItemExpandToggle"));
        auto *detailHost = rowWidget->findChild<QWidget *>(QStringLiteral("actionItemDetailHost"));
        const bool expanded = m_expandedActionItemIndices.contains(row);
        if (expandToggle != nullptr)
        {
            const QSignalBlocker toggleBlocker(expandToggle);
            expandToggle->setChecked(expanded);
            expandToggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        }

        if (detailHost == nullptr)
        {
            continue;
        }

        if (expanded)
        {
            detailHost->show();
        }
        else
        {
            detailHost->hide();
        }
    }

    if (m_actionItemListHost != nullptr)
    {
        m_actionItemListHost->updateGeometry();
    }

    if (scrollToActive && scrollRow >= 0)
    {
        ensureActionItemRowVisible(scrollRow);
    }
    else if (m_actionItemScroll != nullptr && m_actionItemScroll->verticalScrollBar() != nullptr)
    {
        QScrollBar *bar = m_actionItemScroll->verticalScrollBar();
        bar->setValue(savedScroll);
        QTimer::singleShot(0, this, [this, savedScroll]()
                           {
                               if (m_actionItemScroll == nullptr || m_actionItemScroll->verticalScrollBar() == nullptr)
                               {
                                   return;
                               }
                               m_actionItemScroll->verticalScrollBar()->setValue(savedScroll);
                           });
    }
}

void SettingsWindow::refreshActionItemList()
{
    const int actionIndex = currentActionIndex();
    if (actionIndex < 0 || m_actionItemListLayout == nullptr)
    {
        return;
    }

    const int selected = m_currentActionItemIndex;

    while (QLayoutItem *item = m_actionItemListLayout->takeAt(0))
    {
        if (QWidget *widget = item->widget())
        {
            widget->deleteLater();
        }
        delete item;
    }

    const int count = m_actions[actionIndex].itemCount();
    for (int itemIndex = 0; itemIndex < count; ++itemIndex)
    {
        const ActionItem *item = m_actions[actionIndex].item(itemIndex);
        ActionItemListRow row = makeActionItemListRow(m_actionItemListHost, describeActionItem(item));
        row.moveUpButton->setEnabled(itemIndex > 0);
        row.moveDownButton->setEnabled(itemIndex + 1 < count);
        if (auto *header = row.widget->findChild<QWidget *>(QStringLiteral("actionItemRowHeader")))
        {
            header->setProperty("actionItemIndex", itemIndex);
            header->installEventFilter(this);
        }
        if (m_expandedActionItemIndices.contains(itemIndex))
        {
            const QSignalBlocker toggleBlocker(row.expandToggle);
            row.expandToggle->setChecked(true);
            row.expandToggle->setArrowType(Qt::DownArrow);
        }
        m_actionItemListLayout->addWidget(row.widget);
        populateActionItemDetail(row.detailHost, itemIndex);

        connect(row.expandToggle, &QToolButton::toggled, this, [this, itemIndex](bool expanded)
                {
                    if (m_isRefreshing)
                    {
                        return;
                    }
                    if (expanded)
                    {
                        m_expandedActionItemIndices.insert(itemIndex);
                        if (m_currentActionItemIndex != itemIndex)
                        {
                            m_currentActionItemIndex = itemIndex;
                            syncActionItemRowSelection();
                        }
                        syncActionItemExpansion(true);
                        return;
                    }
                    m_expandedActionItemIndices.remove(itemIndex);
                    syncActionItemExpansion(false);
                });
        connect(row.moveUpButton, &QToolButton::clicked, this, [this, itemIndex]()
                {
                    const int actionIndex = currentActionIndex();
                    if (actionIndex < 0 || itemIndex <= 0)
                    {
                        return;
                    }
                    m_actions[actionIndex].moveItem(itemIndex, itemIndex - 1);
                    remapExpandedActionItems(itemIndex, itemIndex - 1);
                    m_currentActionItemIndex = itemIndex - 1;
                    refreshActionEditor();
                });
        connect(row.moveDownButton, &QToolButton::clicked, this, [this, itemIndex, count]()
                {
                    const int actionIndex = currentActionIndex();
                    if (actionIndex < 0 || itemIndex < 0 || itemIndex + 1 >= count)
                    {
                        return;
                    }
                    m_actions[actionIndex].moveItem(itemIndex, itemIndex + 1);
                    remapExpandedActionItems(itemIndex, itemIndex + 1);
                    m_currentActionItemIndex = itemIndex + 1;
                    refreshActionEditor();
                });
        connect(row.removeButton, &QToolButton::clicked, this, [this, itemIndex]()
                {
                    const int actionIndex = currentActionIndex();
                    if (actionIndex < 0 || itemIndex < 0)
                    {
                        return;
                    }
                    m_actions[actionIndex].removeItem(itemIndex);
                    remapExpandedActionItems(itemIndex, -1);
                    const int newCount = m_actions[actionIndex].itemCount();
                    if (m_currentActionItemIndex >= newCount)
                    {
                        m_currentActionItemIndex = newCount - 1;
                    }
                    refreshActionEditor();
                });
    }

    if (selected >= 0 && selected < count)
    {
        m_currentActionItemIndex = selected;
    }
    else if (count > 0)
    {
        m_currentActionItemIndex = 0;
    }
    else
    {
        m_currentActionItemIndex = -1;
    }
    syncActionItemRowSelection();
    syncActionItemExpansion();
}

void SettingsWindow::refreshActionSummary()
{
    const int actionIndex = currentActionIndex();
    if (actionIndex < 0)
    {
        m_actionSequenceLabel->clear();
        return;
    }

    QStringList parts;
    for (const auto &item : m_actions[actionIndex].items())
    {
        parts.append(describeActionItem(item.get()));
    }

    if (parts.isEmpty())
    {
        m_actionSequenceLabel->setText("No action items yet.");
        return;
    }

    m_actionSequenceLabel->setText(parts.join("  ->  "));
}

void SettingsWindow::refreshActionIconPreview()
{
    if (m_actionIconPreview == nullptr)
    {
        return;
    }

    const int index = currentActionIndex();
    if (index < 0 || m_actions[index].iconFilepath().empty())
    {
        m_actionIconPreview->setPixmap(QPixmap());
        m_actionIconPreview->setText("—");
        return;
    }

    const QPixmap pixmap(QString::fromStdString(m_actions[index].iconFilepath()));
    if (pixmap.isNull())
    {
        m_actionIconPreview->setPixmap(QPixmap());
        m_actionIconPreview->setText("?");
        return;
    }

    m_actionIconPreview->setText(QString());
    m_actionIconPreview->setPixmap(
        pixmap.scaled(m_actionIconPreview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

void SettingsWindow::refreshSlotActionCombo()
{
    // Footer combo picks which action Add will insert. Slots are fixed after
    // add; change one by removing it and adding again.
    QSignalBlocker blocker(m_slotActionCombo);
    const QString previousId = m_slotActionCombo->currentData().toString();
    m_slotActionCombo->clear();
    for (const Action &action : m_actions)
    {
        m_slotActionCombo->addItem(QString::fromStdString(action.name()), QString::fromStdString(action.id()));
    }
    const int previousIndex = m_slotActionCombo->findData(previousId);
    if (previousIndex >= 0)
    {
        m_slotActionCombo->setCurrentIndex(previousIndex);
    }
    else if (m_slotActionCombo->count() > 0)
    {
        m_slotActionCombo->setCurrentIndex(0);
    }
}

void SettingsWindow::refreshMenuTargetCombo()
{
    QSignalBlocker blocker(m_menuTargetCombo);
    m_isRefreshing = true;
    m_menuTargetCombo->clear();
    for (const Menu &menu : m_menus)
    {
        m_menuTargetCombo->addItem(QString::fromStdString(menu.name()), QString::fromStdString(menu.id()));
    }

    const int actionIndex = currentActionIndex();
    const int itemIndex = currentActionItemIndex();
    auto *item = actionIndex >= 0 ? dynamic_cast<AI_Menu *>(m_actions[actionIndex].item(itemIndex)) : nullptr;
    if (item != nullptr)
    {
        const int comboIndex = m_menuTargetCombo->findData(QString::fromStdString(item->menuId));
        if (comboIndex >= 0)
        {
            m_menuTargetCombo->setCurrentIndex(comboIndex);
        }
    }
    m_isRefreshing = false;
}

void SettingsWindow::touchActionItemPresentation(int itemIndex)
{
    const int actionIndex = currentActionIndex();
    if (actionIndex < 0)
    {
        return;
    }

    QWidget *row = actionItemRowWidget(itemIndex);
    if (row == nullptr)
    {
        return;
    }

    auto *label = row->findChild<QLabel *>(QStringLiteral("reorderableListRowLabel"));
    if (label == nullptr)
    {
        return;
    }

    label->setText(describeActionItem(m_actions[actionIndex].item(itemIndex)));
    refreshActionSummary();
}

void SettingsWindow::populateActionItemDetail(QWidget *host, int itemIndex)
{
    auto *outerLayout = qobject_cast<QVBoxLayout *>(host->layout());
    if (outerLayout == nullptr)
    {
        return;
    }
    clearLayoutWidgets(outerLayout);

    const int actionIndex = currentActionIndex();
    if (actionIndex < 0 || itemIndex < 0 || itemIndex >= m_actions[actionIndex].itemCount())
    {
        return;
    }

    ActionItem *item = m_actions[actionIndex].item(itemIndex);
    if (item == nullptr)
    {
        return;
    }

    const auto touch = [this, itemIndex]()
    { touchActionItemPresentation(itemIndex); };

    auto *page = new QWidget(host);
    outerLayout->addWidget(page);

    if (auto *launch = dynamic_cast<AI_LaunchApp *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *presetCombo = new QComboBox(page);
        for (const LaunchPresetOption &option : kLaunchPresetOptions)
        {
            presetCombo->addItem(option.label, option.id);
        }
        auto *customPathEdit = new QLineEdit(page);
        auto *browseButton = new QPushButton(QStringLiteral("Browse..."), page);

        const QString presetId = QString::fromStdString(launch->presetId);
        int comboIndex = presetCombo->findData(presetId);
        if (comboIndex < 0)
        {
            comboIndex = presetCombo->findData(QStringLiteral("custom"));
        }
        presetCombo->setCurrentIndex(comboIndex >= 0 ? comboIndex : 0);
        customPathEdit->setText(QString::fromStdString(launch->customTarget));
        const bool isCustom = launch->presetId == "custom";
        customPathEdit->setEnabled(isCustom);
        browseButton->setEnabled(isCustom);

        form->addRow(QStringLiteral("App"), presetCombo);
        form->addRow(QStringLiteral("Custom Path"), customPathEdit);
        form->addRow(QString(), browseButton);

        connect(presetCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [this, itemIndex, presetCombo, customPathEdit, browseButton, touch](int index)
                {
                    if (index < 0)
                    {
                        return;
                    }
                    auto *launchItem = dynamic_cast<AI_LaunchApp *>(
                        m_actions[currentActionIndex()].item(itemIndex));
                    if (launchItem == nullptr)
                    {
                        return;
                    }
                    launchItem->presetId = presetCombo->itemData(index).toString().toStdString();
                    if (launchItem->presetId != "custom")
                    {
                        launchItem->customTarget =
                            launchPresetTarget(launchItem->presetId).toStdString();
                    }
                    const bool custom = launchItem->presetId == "custom";
                    customPathEdit->setEnabled(custom);
                    browseButton->setEnabled(custom);
                    touch();
                });
        connect(customPathEdit, &QLineEdit::textEdited, this,
                [this, itemIndex, touch](const QString &text)
                {
                    auto *launchItem = dynamic_cast<AI_LaunchApp *>(
                        m_actions[currentActionIndex()].item(itemIndex));
                    if (launchItem != nullptr)
                    {
                        launchItem->customTarget = text.toStdString();
                        touch();
                    }
                });
        connect(browseButton, &QPushButton::clicked, this,
                [this, itemIndex, presetCombo, customPathEdit, touch]()
                {
                    auto *launchItem = dynamic_cast<AI_LaunchApp *>(
                        m_actions[currentActionIndex()].item(itemIndex));
                    if (launchItem == nullptr)
                    {
                        return;
                    }
                    const QString selectedPath = QFileDialog::getOpenFileName(
                        this,
                        QStringLiteral("Choose App or Script"),
                        QString::fromStdString(launchItem->customTarget),
                        QStringLiteral("Apps and Scripts (*.exe *.bat *.cmd *.ps1 *.py *.lnk);;All Files (*.*)"));
                    if (selectedPath.isEmpty())
                    {
                        return;
                    }
                    launchItem->presetId = "custom";
                    launchItem->customTarget = selectedPath.toStdString();
                    const QSignalBlocker presetBlocker(presetCombo);
                    const int customIndex = presetCombo->findData(QStringLiteral("custom"));
                    if (customIndex >= 0)
                    {
                        presetCombo->setCurrentIndex(customIndex);
                    }
                    customPathEdit->setText(selectedPath);
                    touch();
                });
        return;
    }

    if (auto *script = dynamic_cast<AI_Script *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *pathEdit = new QLineEdit(page);
        pathEdit->setText(QString::fromStdString(script->filepath));
        auto *browseButton = new QPushButton(QStringLiteral("Browse..."), page);
        form->addRow(QStringLiteral("Path"), pathEdit);
        form->addRow(QString(), browseButton);

        connect(pathEdit, &QLineEdit::textEdited, this,
                [this, itemIndex, touch](const QString &text)
                {
                    auto *scriptItem = dynamic_cast<AI_Script *>(
                        m_actions[currentActionIndex()].item(itemIndex));
                    if (scriptItem != nullptr)
                    {
                        scriptItem->filepath = text.toStdString();
                        touch();
                    }
                });
        connect(browseButton, &QPushButton::clicked, this,
                [this, itemIndex, pathEdit, touch]()
                {
                    auto *scriptItem = dynamic_cast<AI_Script *>(
                        m_actions[currentActionIndex()].item(itemIndex));
                    if (scriptItem == nullptr)
                    {
                        return;
                    }
                    const QString selectedPath = QFileDialog::getOpenFileName(
                        this,
                        QStringLiteral("Choose App or Script"),
                        QString::fromStdString(scriptItem->filepath),
                        QStringLiteral("Apps and Scripts (*.exe *.bat *.cmd *.ps1 *.py *.lnk);;All Files (*.*)"));
                    if (selectedPath.isEmpty())
                    {
                        return;
                    }
                    scriptItem->filepath = selectedPath.toStdString();
                    pathEdit->setText(selectedPath);
                    touch();
                });
        return;
    }

    if (auto *delay = dynamic_cast<AI_Delay *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *delaySpin = new QSpinBox(page);
        delaySpin->setRange(0, 86400000);
        delaySpin->setValue(delay->durationMs);
        form->addRow(QStringLiteral("Milliseconds"), delaySpin);
        connect(delaySpin, qOverload<int>(&QSpinBox::valueChanged), this,
                [this, itemIndex, touch](int value)
                {
                    auto *delayItem = dynamic_cast<AI_Delay *>(
                        m_actions[currentActionIndex()].item(itemIndex));
                    if (delayItem != nullptr)
                    {
                        delayItem->durationMs = value;
                        touch();
                    }
                });
        return;
    }

    if (dynamic_cast<AI_Close *>(item) != nullptr)
    {
        auto *layout = new QVBoxLayout(page);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(new QLabel(QStringLiteral("Close has no extra settings."), page));
        return;
    }

    if (auto *menuItem = dynamic_cast<AI_Menu *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *menuCombo = new QComboBox(page);
        for (const Menu &menu : m_menus)
        {
            menuCombo->addItem(QString::fromStdString(menu.name()), QString::fromStdString(menu.id()));
        }
        const int menuIndex = menuCombo->findData(QString::fromStdString(menuItem->menuId));
        if (menuIndex >= 0)
        {
            menuCombo->setCurrentIndex(menuIndex);
        }
        form->addRow(QStringLiteral("Target Menu"), menuCombo);
        connect(menuCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [this, itemIndex, menuCombo, touch](int index)
                {
                    if (index < 0)
                    {
                        return;
                    }
                    auto *target = dynamic_cast<AI_Menu *>(m_actions[currentActionIndex()].item(itemIndex));
                    if (target != nullptr)
                    {
                        target->menuId = menuCombo->itemData(index).toString().toStdString();
                        touch();
                    }
                });
        return;
    }

    if (auto *keystroke = dynamic_cast<AI_Keystroke *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *modifiers = new QWidget(page);
        auto *modifiersLayout = new QHBoxLayout(modifiers);
        modifiersLayout->setContentsMargins(0, 0, 0, 0);
        modifiersLayout->setSpacing(8);
        auto *ctrlCheck = new QCheckBox(QStringLiteral("Ctrl"), modifiers);
        auto *altCheck = new QCheckBox(QStringLiteral("Alt"), modifiers);
        auto *shiftCheck = new QCheckBox(QStringLiteral("Shift"), modifiers);
        auto *winCheck = new QCheckBox(QStringLiteral("Win"), modifiers);
        modifiersLayout->addWidget(ctrlCheck);
        modifiersLayout->addWidget(altCheck);
        modifiersLayout->addWidget(shiftCheck);
        modifiersLayout->addWidget(winCheck);

        auto *keyCombo = new QComboBox(page);
        fillKeystrokeKeyCombo(keyCombo, [this](int vk) { return keyDisplayName(vk); });
        auto *holdSpin = new QDoubleSpinBox(page);
        holdSpin->setRange(0.0, 3600.0);
        holdSpin->setDecimals(2);
        holdSpin->setSingleStep(0.1);
        holdSpin->setSuffix(QStringLiteral(" s"));
        auto *proceedCheck = new QCheckBox(QStringLiteral("Continue immediately"), page);
        proceedCheck->setToolTip(
            QStringLiteral("Starts the next step right away instead of waiting for this key to be released."));

        ctrlCheck->setChecked((keystroke->modifiers & 0x0002) != 0);
        altCheck->setChecked((keystroke->modifiers & 0x0001) != 0);
        shiftCheck->setChecked((keystroke->modifiers & 0x0004) != 0);
        winCheck->setChecked((keystroke->modifiers & 0x0008) != 0);
        const int keyIndex = keyCombo->findData(keystroke->keycode);
        keyCombo->setCurrentIndex(keyIndex >= 0 ? keyIndex : 0);
        holdSpin->setValue(keystroke->holdDurationSec);
        proceedCheck->setChecked(keystroke->proceed);

        form->addRow(QStringLiteral("Modifiers"), modifiers);
        form->addRow(QStringLiteral("Main Key"), keyCombo);
        form->addRow(QStringLiteral("Hold Time"), holdSpin);
        form->addRow(QString(), proceedCheck);

        auto applyKeystroke = [this, itemIndex, ctrlCheck, altCheck, shiftCheck, winCheck, keyCombo,
                               holdSpin, proceedCheck, touch]()
        {
            auto *keyItem = dynamic_cast<AI_Keystroke *>(m_actions[currentActionIndex()].item(itemIndex));
            if (keyItem == nullptr)
            {
                return;
            }
            keyItem->modifiers = modifierMask(
                ctrlCheck->isChecked(), altCheck->isChecked(), shiftCheck->isChecked(),
                winCheck->isChecked());
            keyItem->keycode = keyCombo->currentData().toInt();
            keyItem->holdDurationSec = static_cast<float>(holdSpin->value());
            keyItem->proceed = proceedCheck->isChecked();
            touch();
        };
        connect(ctrlCheck, &QCheckBox::toggled, this, [applyKeystroke](bool) { applyKeystroke(); });
        connect(altCheck, &QCheckBox::toggled, this, [applyKeystroke](bool) { applyKeystroke(); });
        connect(shiftCheck, &QCheckBox::toggled, this, [applyKeystroke](bool) { applyKeystroke(); });
        connect(winCheck, &QCheckBox::toggled, this, [applyKeystroke](bool) { applyKeystroke(); });
        connect(keyCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [applyKeystroke](int) { applyKeystroke(); });
        connect(holdSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
                [applyKeystroke](double) { applyKeystroke(); });
        connect(proceedCheck, &QCheckBox::toggled, this, [applyKeystroke](bool) { applyKeystroke(); });
        return;
    }

    if (auto *mouseMove = dynamic_cast<AI_MouseMove *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *xSpin = new QSpinBox(page);
        auto *ySpin = new QSpinBox(page);
        xSpin->setRange(-100000, 100000);
        ySpin->setRange(-100000, 100000);
        xSpin->setValue(mouseMove->x);
        ySpin->setValue(mouseMove->y);
        form->addRow(QStringLiteral("X"), xSpin);
        form->addRow(QStringLiteral("Y"), ySpin);
        connect(xSpin, qOverload<int>(&QSpinBox::valueChanged), this,
                [this, itemIndex, touch](int value)
                {
                    auto *moveItem = dynamic_cast<AI_MouseMove *>(
                        m_actions[currentActionIndex()].item(itemIndex));
                    if (moveItem != nullptr)
                    {
                        moveItem->x = value;
                        touch();
                    }
                });
        connect(ySpin, qOverload<int>(&QSpinBox::valueChanged), this,
                [this, itemIndex, touch](int value)
                {
                    auto *moveItem = dynamic_cast<AI_MouseMove *>(
                        m_actions[currentActionIndex()].item(itemIndex));
                    if (moveItem != nullptr)
                    {
                        moveItem->y = value;
                        touch();
                    }
                });
        return;
    }

    if (auto *mouseButton = dynamic_cast<AI_MouseButton *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *modifiers = new QWidget(page);
        auto *modifiersLayout = new QHBoxLayout(modifiers);
        modifiersLayout->setContentsMargins(0, 0, 0, 0);
        modifiersLayout->setSpacing(8);
        auto *ctrlCheck = new QCheckBox(QStringLiteral("Ctrl"), modifiers);
        auto *altCheck = new QCheckBox(QStringLiteral("Alt"), modifiers);
        auto *shiftCheck = new QCheckBox(QStringLiteral("Shift"), modifiers);
        auto *winCheck = new QCheckBox(QStringLiteral("Win"), modifiers);
        modifiersLayout->addWidget(ctrlCheck);
        modifiersLayout->addWidget(altCheck);
        modifiersLayout->addWidget(shiftCheck);
        modifiersLayout->addWidget(winCheck);

        auto *buttonCombo = new QComboBox(page);
        buttonCombo->addItem(QStringLiteral("Left"), 0);
        buttonCombo->addItem(QStringLiteral("Right"), 1);
        buttonCombo->addItem(QStringLiteral("Middle"), 2);
        auto *holdSpin = new QDoubleSpinBox(page);
        holdSpin->setRange(0.0, 3600.0);
        holdSpin->setDecimals(2);
        holdSpin->setSingleStep(0.1);
        holdSpin->setSuffix(QStringLiteral(" s"));
        auto *proceedCheck = new QCheckBox(QStringLiteral("Continue immediately"), page);
        proceedCheck->setToolTip(
            QStringLiteral("Starts the next step right away instead of waiting for this click to finish."));

        const int buttonIndex = buttonCombo->findData(mouseButton->button);
        buttonCombo->setCurrentIndex(buttonIndex >= 0 ? buttonIndex : 0);
        ctrlCheck->setChecked((mouseButton->modifiers & 0x0002) != 0);
        altCheck->setChecked((mouseButton->modifiers & 0x0001) != 0);
        shiftCheck->setChecked((mouseButton->modifiers & 0x0004) != 0);
        winCheck->setChecked((mouseButton->modifiers & 0x0008) != 0);
        holdSpin->setValue(mouseButton->holdDurationSec);
        proceedCheck->setChecked(mouseButton->proceed);

        form->addRow(QStringLiteral("Modifiers"), modifiers);
        form->addRow(QStringLiteral("Button"), buttonCombo);
        form->addRow(QStringLiteral("Hold Time"), holdSpin);
        form->addRow(QString(), proceedCheck);

        auto applyMouseButton = [this, itemIndex, buttonCombo, ctrlCheck, altCheck, shiftCheck,
                                 winCheck, holdSpin, proceedCheck, touch]()
        {
            auto *btnItem = dynamic_cast<AI_MouseButton *>(
                m_actions[currentActionIndex()].item(itemIndex));
            if (btnItem == nullptr)
            {
                return;
            }
            btnItem->button = buttonCombo->currentData().toInt();
            btnItem->modifiers = modifierMask(
                ctrlCheck->isChecked(), altCheck->isChecked(), shiftCheck->isChecked(),
                winCheck->isChecked());
            btnItem->holdDurationSec = static_cast<float>(holdSpin->value());
            btnItem->proceed = proceedCheck->isChecked();
            touch();
        };
        connect(buttonCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [applyMouseButton](int) { applyMouseButton(); });
        connect(ctrlCheck, &QCheckBox::toggled, this, [applyMouseButton](bool) { applyMouseButton(); });
        connect(altCheck, &QCheckBox::toggled, this, [applyMouseButton](bool) { applyMouseButton(); });
        connect(shiftCheck, &QCheckBox::toggled, this, [applyMouseButton](bool) { applyMouseButton(); });
        connect(winCheck, &QCheckBox::toggled, this, [applyMouseButton](bool) { applyMouseButton(); });
        connect(holdSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
                [applyMouseButton](double) { applyMouseButton(); });
        connect(proceedCheck, &QCheckBox::toggled, this, [applyMouseButton](bool) { applyMouseButton(); });
        return;
    }

    if (auto *mouseScroll = dynamic_cast<AI_MouseScroll *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *modifiers = new QWidget(page);
        auto *modifiersLayout = new QHBoxLayout(modifiers);
        modifiersLayout->setContentsMargins(0, 0, 0, 0);
        modifiersLayout->setSpacing(8);
        auto *ctrlCheck = new QCheckBox(QStringLiteral("Ctrl"), modifiers);
        auto *altCheck = new QCheckBox(QStringLiteral("Alt"), modifiers);
        auto *shiftCheck = new QCheckBox(QStringLiteral("Shift"), modifiers);
        auto *winCheck = new QCheckBox(QStringLiteral("Win"), modifiers);
        modifiersLayout->addWidget(ctrlCheck);
        modifiersLayout->addWidget(altCheck);
        modifiersLayout->addWidget(shiftCheck);
        modifiersLayout->addWidget(winCheck);

        auto *dxSpin = new QSpinBox(page);
        auto *dySpin = new QSpinBox(page);
        dxSpin->setRange(-12000, 12000);
        dySpin->setRange(-12000, 12000);
        dxSpin->setSingleStep(120);
        dySpin->setSingleStep(120);
        auto *intervalSpin = new QDoubleSpinBox(page);
        intervalSpin->setRange(0.001, 5.0);
        intervalSpin->setDecimals(3);
        intervalSpin->setSingleStep(0.001);
        intervalSpin->setSuffix(QStringLiteral(" s"));
        auto *holdSpin = new QDoubleSpinBox(page);
        holdSpin->setRange(0.0, 3600.0);
        holdSpin->setDecimals(2);
        holdSpin->setSingleStep(0.1);
        holdSpin->setSuffix(QStringLiteral(" s"));
        auto *proceedCheck = new QCheckBox(QStringLiteral("Continue immediately"), page);
        proceedCheck->setToolTip(
            QStringLiteral("Starts the next step right away instead of waiting for this scroll to finish."));

        dxSpin->setValue(mouseScroll->dx);
        dySpin->setValue(mouseScroll->dy);
        ctrlCheck->setChecked((mouseScroll->modifiers & 0x0002) != 0);
        altCheck->setChecked((mouseScroll->modifiers & 0x0001) != 0);
        shiftCheck->setChecked((mouseScroll->modifiers & 0x0004) != 0);
        winCheck->setChecked((mouseScroll->modifiers & 0x0008) != 0);
        intervalSpin->setValue(mouseScroll->intervalSec);
        holdSpin->setValue(mouseScroll->holdDurationSec);
        proceedCheck->setChecked(mouseScroll->proceed);

        form->addRow(QStringLiteral("Modifiers"), modifiers);
        form->addRow(QStringLiteral("Horizontal"), dxSpin);
        form->addRow(QStringLiteral("Vertical"), dySpin);
        form->addRow(QStringLiteral("Tick Interval"), intervalSpin);
        form->addRow(QStringLiteral("Hold Time"), holdSpin);
        form->addRow(QString(), proceedCheck);

        auto applyScroll = [this, itemIndex, dxSpin, dySpin, ctrlCheck, altCheck, shiftCheck, winCheck,
                            intervalSpin, holdSpin, proceedCheck, touch]()
        {
            auto *scrollItem = dynamic_cast<AI_MouseScroll *>(
                m_actions[currentActionIndex()].item(itemIndex));
            if (scrollItem == nullptr)
            {
                return;
            }
            scrollItem->dx = dxSpin->value();
            scrollItem->dy = dySpin->value();
            scrollItem->modifiers = modifierMask(
                ctrlCheck->isChecked(), altCheck->isChecked(), shiftCheck->isChecked(),
                winCheck->isChecked());
            scrollItem->intervalSec = static_cast<float>(intervalSpin->value());
            scrollItem->holdDurationSec = static_cast<float>(holdSpin->value());
            scrollItem->proceed = proceedCheck->isChecked();
            touch();
        };
        connect(dxSpin, qOverload<int>(&QSpinBox::valueChanged), this, [applyScroll](int) { applyScroll(); });
        connect(dySpin, qOverload<int>(&QSpinBox::valueChanged), this, [applyScroll](int) { applyScroll(); });
        connect(ctrlCheck, &QCheckBox::toggled, this, [applyScroll](bool) { applyScroll(); });
        connect(altCheck, &QCheckBox::toggled, this, [applyScroll](bool) { applyScroll(); });
        connect(shiftCheck, &QCheckBox::toggled, this, [applyScroll](bool) { applyScroll(); });
        connect(winCheck, &QCheckBox::toggled, this, [applyScroll](bool) { applyScroll(); });
        connect(intervalSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
                [applyScroll](double) { applyScroll(); });
        connect(holdSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
                [applyScroll](double) { applyScroll(); });
        connect(proceedCheck, &QCheckBox::toggled, this, [applyScroll](bool) { applyScroll(); });
        return;
    }

    if (auto *cancel = dynamic_cast<AI_Cancel *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *levelCombo = new QComboBox(page);
        levelCombo->addItem(QStringLiteral("Most Recent"), static_cast<int>(CancelLevel::MostRecent));
        levelCombo->addItem(QStringLiteral("Channel"), static_cast<int>(CancelLevel::Channel));
        levelCombo->addItem(QStringLiteral("All"), static_cast<int>(CancelLevel::All));
        auto *channelSpin = new QSpinBox(page);
        channelSpin->setRange(0, 1000000);
        auto *helpLabel = new QLabel(page);
        helpLabel->setWordWrap(true);

        const int levelIndex = levelCombo->findData(static_cast<int>(cancel->level));
        levelCombo->setCurrentIndex(levelIndex >= 0 ? levelIndex : 0);
        channelSpin->setValue(static_cast<int>(cancel->channel));
        helpLabel->setText(cancelHelpForLevel(cancel->level));
        setCancelChannelRowVisible(form, channelSpin, cancel->level);

        form->addRow(QStringLiteral("Level"), levelCombo);
        form->addRow(QStringLiteral("Channel"), channelSpin);
        form->addRow(helpLabel);

        auto applyCancel = [this, itemIndex, levelCombo, channelSpin, helpLabel, form, touch]()
        {
            auto *cancelItem = dynamic_cast<AI_Cancel *>(m_actions[currentActionIndex()].item(itemIndex));
            if (cancelItem == nullptr)
            {
                return;
            }
            cancelItem->level = static_cast<CancelLevel>(levelCombo->currentData().toInt());
            cancelItem->channel = static_cast<uint32_t>(channelSpin->value());
            setCancelChannelRowVisible(form, channelSpin, cancelItem->level);
            helpLabel->setText(cancelHelpForLevel(cancelItem->level));
            touch();
        };
        connect(levelCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [applyCancel](int) { applyCancel(); });
        connect(channelSpin, qOverload<int>(&QSpinBox::valueChanged), this,
                [applyCancel](int) { applyCancel(); });
        return;
    }

    if (auto *recent = dynamic_cast<AI_NthRecent *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *nthSpin = new QSpinBox(page);
        nthSpin->setRange(1, 1000);
        nthSpin->setValue(std::max(1, recent->n));
        auto *helpLabel = new QLabel(
            QStringLiteral("Runs the Nth most recently launched action from the wheel (1 = most recent)."),
            page);
        helpLabel->setWordWrap(true);
        form->addRow(QStringLiteral("N (1 = top)"), nthSpin);
        form->addRow(helpLabel);
        connect(nthSpin, qOverload<int>(&QSpinBox::valueChanged), this,
                [this, itemIndex, touch](int value)
                {
                    auto *recentItem = dynamic_cast<AI_NthRecent *>(
                        m_actions[currentActionIndex()].item(itemIndex));
                    if (recentItem != nullptr)
                    {
                        recentItem->n = value;
                        touch();
                    }
                });
        return;
    }

    if (auto *frequent = dynamic_cast<AI_NthFrequent *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *nthSpin = new QSpinBox(page);
        nthSpin->setRange(1, 1000);
        nthSpin->setValue(std::max(1, frequent->n));
        auto *helpLabel = new QLabel(
            QStringLiteral("Runs the Nth most frequently launched action from the wheel (1 = most used)."),
            page);
        helpLabel->setWordWrap(true);
        auto *resetButton = new QPushButton(QStringLiteral("Reset all frequencies"), page);
        resetButton->setToolTip(
            QStringLiteral("Clears how often each action has been used. The recent-actions list is not cleared."));
        form->addRow(QStringLiteral("N (1 = top)"), nthSpin);
        form->addRow(helpLabel);
        form->addRow(resetButton);
        connect(nthSpin, qOverload<int>(&QSpinBox::valueChanged), this,
                [this, itemIndex, touch](int value)
                {
                    auto *frequentItem = dynamic_cast<AI_NthFrequent *>(
                        m_actions[currentActionIndex()].item(itemIndex));
                    if (frequentItem != nullptr)
                    {
                        frequentItem->n = value;
                        touch();
                    }
                });
        connect(resetButton, &QPushButton::clicked, this, [this]()
                {
                    const auto answer = QMessageBox::question(
                        this,
                        QStringLiteral("Reset Frequencies"),
                        QStringLiteral("Clear how often each action has been used? Most Frequent ranking "
                                       "will start over. The recent-actions list is not affected."),
                        QMessageBox::Yes | QMessageBox::No,
                        QMessageBox::No);
                    if (answer != QMessageBox::Yes)
                    {
                        return;
                    }
                    App::instance().resetActionFrequencies();
                    QMessageBox::information(
                        this, QStringLiteral("Frequencies Reset"),
                        QStringLiteral("All action launch frequencies have been cleared."));
                });
        return;
    }

    if (auto *socket = dynamic_cast<AI_Socket *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *protocolCombo = new QComboBox(page);
        protocolCombo->addItem(QStringLiteral("UDP"), static_cast<int>(Platform::SocketProtocol::Udp));
        protocolCombo->addItem(QStringLiteral("TCP"), static_cast<int>(Platform::SocketProtocol::Tcp));
        protocolCombo->addItem(QStringLiteral("HTTP"), static_cast<int>(Platform::SocketProtocol::Http));
        protocolCombo->addItem(QStringLiteral("WebSocket"),
                               static_cast<int>(Platform::SocketProtocol::WebSocket));
        auto *destinationEdit = new QLineEdit(page);
        destinationEdit->setPlaceholderText(QStringLiteral("host:port or URL"));
        auto *messageEdit = new QLineEdit(page);
        auto *httpMethodEdit = new QLineEdit(page);

        const int protocolIndex = protocolCombo->findData(static_cast<int>(socket->protocol));
        protocolCombo->setCurrentIndex(protocolIndex >= 0 ? protocolIndex : 0);
        destinationEdit->setText(QString::fromStdString(socket->outputDst));
        messageEdit->setText(QString::fromStdString(socket->socketMsg));
        httpMethodEdit->setText(socket->httpMethod.empty() ? QStringLiteral("POST")
                                                             : QString::fromStdString(socket->httpMethod));
        httpMethodEdit->setEnabled(socket->protocol == Platform::SocketProtocol::Http);

        form->addRow(QStringLiteral("Protocol"), protocolCombo);
        form->addRow(QStringLiteral("Destination"), destinationEdit);
        form->addRow(QStringLiteral("Message"), messageEdit);
        form->addRow(QStringLiteral("HTTP Method"), httpMethodEdit);

        auto applySocket = [this, itemIndex, protocolCombo, destinationEdit, messageEdit, httpMethodEdit,
                            touch]()
        {
            auto *socketItem = dynamic_cast<AI_Socket *>(m_actions[currentActionIndex()].item(itemIndex));
            if (socketItem == nullptr)
            {
                return;
            }
            socketItem->protocol =
                static_cast<Platform::SocketProtocol>(protocolCombo->currentData().toInt());
            socketItem->outputDst = destinationEdit->text().trimmed().toStdString();
            socketItem->socketMsg = messageEdit->text().toStdString();
            socketItem->httpMethod = httpMethodEdit->text().trimmed().toStdString();
            if (socketItem->httpMethod.empty())
            {
                socketItem->httpMethod = "POST";
            }
            httpMethodEdit->setEnabled(socketItem->protocol == Platform::SocketProtocol::Http);
            touch();
        };
        connect(protocolCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [applySocket](int) { applySocket(); });
        connect(destinationEdit, &QLineEdit::textChanged, this, [applySocket](const QString &) { applySocket(); });
        connect(messageEdit, &QLineEdit::textChanged, this, [applySocket](const QString &) { applySocket(); });
        connect(httpMethodEdit, &QLineEdit::textChanged, this, [applySocket](const QString &) { applySocket(); });
        return;
    }

    if (auto *search = dynamic_cast<AI_Search *>(item))
    {
        auto *form = new QFormLayout(page);
        auto *actionsCheck = new QCheckBox(QStringLiteral("Search actions"), page);
        auto *programsCheck = new QCheckBox(QStringLiteral("Search programs"), page);
        auto *menusCheck = new QCheckBox(QStringLiteral("Search menus"), page);
        auto *webCheck = new QCheckBox(QStringLiteral("Web search fallback"), page);
        auto *webUrlEdit = new QLineEdit(page);
        webUrlEdit->setPlaceholderText(QStringLiteral("https://www.google.com/search?q={query}"));
        auto *searchHelpLabel = new QLabel(page);
        searchHelpLabel->setWordWrap(true);
        searchHelpLabel->setText(
            QStringLiteral("Opens the search palette with these filters enabled (still toggleable "
                           "in the palette). {query} in the URL is replaced with the search text."));

        actionsCheck->setChecked(search->config.searchActions);
        programsCheck->setChecked(search->config.searchPrograms);
        menusCheck->setChecked(search->config.searchMenus);
        webCheck->setChecked(search->config.webSearch);
        webUrlEdit->setText(QString::fromStdString(search->config.webSearchUrl));
        webUrlEdit->setEnabled(search->config.webSearch);

        form->addRow(QStringLiteral("Filters"), actionsCheck);
        form->addRow(QString(), programsCheck);
        form->addRow(QString(), menusCheck);
        form->addRow(QString(), webCheck);
        form->addRow(QStringLiteral("Web Search URL"), webUrlEdit);
        form->addRow(searchHelpLabel);

        auto applySearch = [this, itemIndex, actionsCheck, programsCheck, menusCheck, webCheck, webUrlEdit,
                              touch]()
        {
            auto *searchItem = dynamic_cast<AI_Search *>(m_actions[currentActionIndex()].item(itemIndex));
            if (searchItem == nullptr)
            {
                return;
            }
            searchItem->config.searchActions = actionsCheck->isChecked();
            searchItem->config.searchPrograms = programsCheck->isChecked();
            searchItem->config.searchMenus = menusCheck->isChecked();
            searchItem->config.webSearch = webCheck->isChecked();
            std::string url = webUrlEdit->text().trimmed().toStdString();
            if (url.empty())
            {
                url = "https://www.google.com/search?q={query}";
            }
            searchItem->config.webSearchUrl = url;
            webUrlEdit->setEnabled(searchItem->config.webSearch);
            touch();
        };
        connect(actionsCheck, &QCheckBox::toggled, this, [applySearch](bool) { applySearch(); });
        connect(programsCheck, &QCheckBox::toggled, this, [applySearch](bool) { applySearch(); });
        connect(menusCheck, &QCheckBox::toggled, this, [applySearch](bool) { applySearch(); });
        connect(webCheck, &QCheckBox::toggled, this, [applySearch](bool) { applySearch(); });
        connect(webUrlEdit, &QLineEdit::textChanged, this, [applySearch](const QString &) { applySearch(); });
        return;
    }

    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *helpLabel = new QLabel(page);
    helpLabel->setWordWrap(true);

    if (auto *release = dynamic_cast<AI_KeyRelease *>(item))
    {
        helpLabel->setText(
            QStringLiteral("Internal key release (keycode %1, mods %2).\n"
                           "Created automatically by Press Keystroke holds for cancel-flush / "
                           "delayed release. Not added from the item picker.")
                .arg(release->keycode)
                .arg(release->modifiers));
    }
    else if (auto *mouseRelease = dynamic_cast<AI_MouseButtonRelease *>(item))
    {
        const char *name = "Left";
        if (mouseRelease->button == 1)
        {
            name = "Right";
        }
        else if (mouseRelease->button == 2)
        {
            name = "Middle";
        }
        helpLabel->setText(
            QStringLiteral("Internal mouse button release (%1, mods %2).\n"
                           "Created automatically by Mouse Button holds for cancel-flush / "
                           "delayed release. Not added from the item picker.")
                .arg(QString::fromUtf8(name))
                .arg(mouseRelease->modifiers));
    }
    else if (auto *mouseScrollRelease = dynamic_cast<AI_MouseScrollRelease *>(item))
    {
        helpLabel->setText(
            QStringLiteral("Internal mouse scroll release (mods %1).\n"
                           "Created automatically by Mouse Scroll holds for cancel-flush / "
                           "delayed release. Not added from the item picker.")
                .arg(mouseScrollRelease->modifiers));
    }
    else if (auto *mouseScrollTick = dynamic_cast<AI_MouseScrollTick *>(item))
    {
        helpLabel->setText(
            QStringLiteral("Internal mouse scroll tick (dx %1, dy %2).\n"
                           "Created automatically by Mouse Scroll holds. "
                           "Not added from the item picker.")
                .arg(mouseScrollTick->dx)
                .arg(mouseScrollTick->dy));
    }
    else
    {
        helpLabel->setText(QStringLiteral("This item has no editable settings."));
    }
    layout->addWidget(helpLabel);
}

void SettingsWindow::refreshItemDetail()
{
    const int actionIndex = currentActionIndex();
    const int itemIndex = currentActionItemIndex();
    if (actionIndex < 0 || itemIndex < 0)
    {
        m_itemDetailStack->setCurrentWidget(m_itemNonePage);
        return;
    }

    ActionItem *item = m_actions[actionIndex].item(itemIndex);
    if (auto *launch = dynamic_cast<AI_LaunchApp *>(item))
    {
        const QSignalBlocker presetBlocker(m_launchPresetCombo);
        const QSignalBlocker pathBlocker(m_launchCustomPathEdit);
        const QString presetId = QString::fromStdString(launch->presetId);
        int comboIndex = m_launchPresetCombo->findData(presetId);
        if (comboIndex < 0)
        {
            comboIndex = m_launchPresetCombo->findData("custom");
        }
        m_launchPresetCombo->setCurrentIndex(comboIndex);
        const bool isCustom = launch->presetId == "custom";
        m_launchCustomPathEdit->setText(QString::fromStdString(launch->customTarget));
        m_launchCustomPathEdit->setEnabled(isCustom);
        m_browseLaunchAppButton->setEnabled(isCustom);
        m_itemDetailStack->setCurrentWidget(m_itemLaunchAppPage);
        return;
    }

    if (auto *script = dynamic_cast<AI_Script *>(item))
    {
        QSignalBlocker blocker(m_scriptPathEdit);
        m_scriptPathEdit->setText(QString::fromStdString(script->filepath));
        m_itemDetailStack->setCurrentWidget(m_itemScriptPage);
        return;
    }

    if (auto *delay = dynamic_cast<AI_Delay *>(item))
    {
        QSignalBlocker blocker(m_delaySpin);
        m_delaySpin->setValue(delay->durationMs);
        m_itemDetailStack->setCurrentWidget(m_itemDelayPage);
        return;
    }

    if (dynamic_cast<AI_Close *>(item) != nullptr)
    {
        m_itemDetailStack->setCurrentWidget(m_itemClosePage);
        return;
    }

    if (dynamic_cast<AI_Menu *>(item) != nullptr)
    {
        refreshMenuTargetCombo();
        m_itemDetailStack->setCurrentWidget(m_itemMenuPage);
        return;
    }

    if (auto *keystroke = dynamic_cast<AI_Keystroke *>(item))
    {
        const QSignalBlocker ctrlBlocker(m_keystrokeCtrlCheck);
        const QSignalBlocker altBlocker(m_keystrokeAltCheck);
        const QSignalBlocker shiftBlocker(m_keystrokeShiftCheck);
        const QSignalBlocker winBlocker(m_keystrokeWinCheck);
        const QSignalBlocker keyBlocker(m_keystrokeKeyCombo);
        const QSignalBlocker holdBlocker(m_keystrokeHoldSpin);
        const QSignalBlocker proceedBlocker(m_keystrokeProceedCheck);
        m_keystrokeCtrlCheck->setChecked((keystroke->modifiers & 0x0002) != 0);
        m_keystrokeAltCheck->setChecked((keystroke->modifiers & 0x0001) != 0);
        m_keystrokeShiftCheck->setChecked((keystroke->modifiers & 0x0004) != 0);
        m_keystrokeWinCheck->setChecked((keystroke->modifiers & 0x0008) != 0);
        const int comboIndex = m_keystrokeKeyCombo->findData(keystroke->keycode);
        m_keystrokeKeyCombo->setCurrentIndex(comboIndex >= 0 ? comboIndex : 0);
        m_keystrokeHoldSpin->setValue(keystroke->holdDurationSec);
        m_keystrokeProceedCheck->setChecked(keystroke->proceed);
        m_itemDetailStack->setCurrentWidget(m_itemKeystrokePage);
        return;
    }

    if (auto *mouseMove = dynamic_cast<AI_MouseMove *>(item))
    {
        const QSignalBlocker xBlocker(m_mouseMoveXSpin);
        const QSignalBlocker yBlocker(m_mouseMoveYSpin);
        m_mouseMoveXSpin->setValue(mouseMove->x);
        m_mouseMoveYSpin->setValue(mouseMove->y);
        m_itemDetailStack->setCurrentWidget(m_itemMouseMovePage);
        return;
    }

    if (auto *mouseButton = dynamic_cast<AI_MouseButton *>(item))
    {
        const QSignalBlocker buttonBlocker(m_mouseButtonCombo);
        const QSignalBlocker ctrlBlocker(m_mouseButtonCtrlCheck);
        const QSignalBlocker altBlocker(m_mouseButtonAltCheck);
        const QSignalBlocker shiftBlocker(m_mouseButtonShiftCheck);
        const QSignalBlocker winBlocker(m_mouseButtonWinCheck);
        const QSignalBlocker holdBlocker(m_mouseButtonHoldSpin);
        const QSignalBlocker proceedBlocker(m_mouseButtonProceedCheck);
        const int buttonIndex = m_mouseButtonCombo->findData(mouseButton->button);
        m_mouseButtonCombo->setCurrentIndex(buttonIndex >= 0 ? buttonIndex : 0);
        m_mouseButtonCtrlCheck->setChecked((mouseButton->modifiers & 0x0002) != 0);
        m_mouseButtonAltCheck->setChecked((mouseButton->modifiers & 0x0001) != 0);
        m_mouseButtonShiftCheck->setChecked((mouseButton->modifiers & 0x0004) != 0);
        m_mouseButtonWinCheck->setChecked((mouseButton->modifiers & 0x0008) != 0);
        m_mouseButtonHoldSpin->setValue(mouseButton->holdDurationSec);
        m_mouseButtonProceedCheck->setChecked(mouseButton->proceed);
        m_itemDetailStack->setCurrentWidget(m_itemMouseButtonPage);
        return;
    }

    if (auto *mouseScroll = dynamic_cast<AI_MouseScroll *>(item))
    {
        const QSignalBlocker dxBlocker(m_mouseScrollDxSpin);
        const QSignalBlocker dyBlocker(m_mouseScrollDySpin);
        const QSignalBlocker ctrlBlocker(m_mouseScrollCtrlCheck);
        const QSignalBlocker altBlocker(m_mouseScrollAltCheck);
        const QSignalBlocker shiftBlocker(m_mouseScrollShiftCheck);
        const QSignalBlocker winBlocker(m_mouseScrollWinCheck);
        const QSignalBlocker intervalBlocker(m_mouseScrollIntervalSpin);
        const QSignalBlocker holdBlocker(m_mouseScrollHoldSpin);
        const QSignalBlocker proceedBlocker(m_mouseScrollProceedCheck);
        m_mouseScrollDxSpin->setValue(mouseScroll->dx);
        m_mouseScrollDySpin->setValue(mouseScroll->dy);
        m_mouseScrollCtrlCheck->setChecked((mouseScroll->modifiers & 0x0002) != 0);
        m_mouseScrollAltCheck->setChecked((mouseScroll->modifiers & 0x0001) != 0);
        m_mouseScrollShiftCheck->setChecked((mouseScroll->modifiers & 0x0004) != 0);
        m_mouseScrollWinCheck->setChecked((mouseScroll->modifiers & 0x0008) != 0);
        m_mouseScrollIntervalSpin->setValue(mouseScroll->intervalSec);
        m_mouseScrollHoldSpin->setValue(mouseScroll->holdDurationSec);
        m_mouseScrollProceedCheck->setChecked(mouseScroll->proceed);
        m_itemDetailStack->setCurrentWidget(m_itemMouseScrollPage);
        return;
    }

    if (auto *cancel = dynamic_cast<AI_Cancel *>(item))
    {
        const QSignalBlocker levelBlocker(m_cancelLevelCombo);
        const QSignalBlocker channelBlocker(m_cancelChannelSpin);
        const int levelIndex = m_cancelLevelCombo->findData(static_cast<int>(cancel->level));
        m_cancelLevelCombo->setCurrentIndex(levelIndex >= 0 ? levelIndex : 0);
        m_cancelChannelSpin->setValue(static_cast<int>(cancel->channel));
        updateCancelChannelVisibility(cancel->level);
        if (cancel->level == CancelLevel::MostRecent)
        {
            m_cancelHelpLabel->setText(
                "Cancels the most recently submitted action on the chosen channel. "
                "Use channel 0 for the most recent action on any channel. "
                "Never cancels the action that contains this item.");
        }
        else if (cancel->level == CancelLevel::Channel)
        {
            m_cancelHelpLabel->setText("Cancels every cancelable action on the chosen channel.");
        }
        else
        {
            m_cancelHelpLabel->setText("Cancels every cancelable action.");
        }
        m_itemDetailStack->setCurrentWidget(m_itemCancelPage);
        return;
    }

    if (auto *recent = dynamic_cast<AI_NthRecent *>(item))
    {
        const QSignalBlocker blocker(m_nthSpin);
        m_nthSpin->setValue(std::max(1, recent->n));
        m_nthHelpLabel->setText("Runs the Nth most recently launched action from the wheel (1 = most recent).");
        m_resetFrequenciesButton->hide();
        m_itemDetailStack->setCurrentWidget(m_itemNthPage);
        return;
    }

    if (auto *frequent = dynamic_cast<AI_NthFrequent *>(item))
    {
        const QSignalBlocker blocker(m_nthSpin);
        m_nthSpin->setValue(std::max(1, frequent->n));
        m_nthHelpLabel->setText("Runs the Nth most frequently launched action from the wheel (1 = most used).");
        m_resetFrequenciesButton->show();
        m_itemDetailStack->setCurrentWidget(m_itemNthPage);
        return;
    }

    if (auto *socket = dynamic_cast<AI_Socket *>(item))
    {
        const QSignalBlocker protocolBlocker(m_socketProtocolCombo);
        const QSignalBlocker destinationBlocker(m_socketDestinationEdit);
        const QSignalBlocker messageBlocker(m_socketMessageEdit);
        const QSignalBlocker methodBlocker(m_socketHttpMethodEdit);
        const int protocolIndex =
            m_socketProtocolCombo->findData(static_cast<int>(socket->protocol));
        m_socketProtocolCombo->setCurrentIndex(protocolIndex >= 0 ? protocolIndex : 0);
        m_socketDestinationEdit->setText(QString::fromStdString(socket->outputDst));
        m_socketMessageEdit->setText(QString::fromStdString(socket->socketMsg));
        m_socketHttpMethodEdit->setText(
            socket->httpMethod.empty() ? QStringLiteral("POST")
                                       : QString::fromStdString(socket->httpMethod));
        const bool isHttp = socket->protocol == Platform::SocketProtocol::Http;
        m_socketHttpMethodEdit->setEnabled(isHttp);
        m_itemDetailStack->setCurrentWidget(m_itemSocketPage);
        return;
    }

    if (auto *search = dynamic_cast<AI_Search *>(item))
    {
        const QSignalBlocker actionsBlocker(m_searchActionsCheck);
        const QSignalBlocker programsBlocker(m_searchProgramsCheck);
        const QSignalBlocker menusBlocker(m_searchMenusCheck);
        const QSignalBlocker webBlocker(m_searchWebCheck);
        const QSignalBlocker urlBlocker(m_searchWebUrlEdit);
        m_searchActionsCheck->setChecked(search->config.searchActions);
        m_searchProgramsCheck->setChecked(search->config.searchPrograms);
        m_searchMenusCheck->setChecked(search->config.searchMenus);
        m_searchWebCheck->setChecked(search->config.webSearch);
        m_searchWebUrlEdit->setText(QString::fromStdString(search->config.webSearchUrl));
        m_searchWebUrlEdit->setEnabled(search->config.webSearch);
        m_itemDetailStack->setCurrentWidget(m_itemSearchPage);
        return;
    }

    if (auto *release = dynamic_cast<AI_KeyRelease *>(item))
    {
        m_keyReleaseHelpLabel->setText(
            QString("Internal key release (keycode %1, mods %2).\n"
                    "Created automatically by Press Keystroke holds for cancel-flush / "
                    "delayed release. Not added from the item picker.")
                .arg(release->keycode)
                .arg(release->modifiers));
        m_itemDetailStack->setCurrentWidget(m_itemKeyReleasePage);
        return;
    }

    if (auto *mouseRelease = dynamic_cast<AI_MouseButtonRelease *>(item))
    {
        const char *name = "Left";
        if (mouseRelease->button == 1)
        {
            name = "Right";
        }
        else if (mouseRelease->button == 2)
        {
            name = "Middle";
        }
        m_keyReleaseHelpLabel->setText(
            QString("Internal mouse button release (%1, mods %2).\n"
                    "Created automatically by Mouse Button holds for cancel-flush / "
                    "delayed release. Not added from the item picker.")
                .arg(name)
                .arg(mouseRelease->modifiers));
        m_itemDetailStack->setCurrentWidget(m_itemKeyReleasePage);
        return;
    }

    if (auto *mouseScrollRelease = dynamic_cast<AI_MouseScrollRelease *>(item))
    {
        m_keyReleaseHelpLabel->setText(
            QString("Internal mouse scroll release (mods %1).\n"
                    "Created automatically by Mouse Scroll holds for cancel-flush / "
                    "delayed release. Not added from the item picker.")
                .arg(mouseScrollRelease->modifiers));
        m_itemDetailStack->setCurrentWidget(m_itemKeyReleasePage);
        return;
    }

    if (auto *mouseScrollTick = dynamic_cast<AI_MouseScrollTick *>(item))
    {
        m_keyReleaseHelpLabel->setText(
            QString("Internal mouse scroll tick (dx %1, dy %2).\n"
                    "Created automatically by Mouse Scroll holds. "
                    "Not added from the item picker.")
                .arg(mouseScrollTick->dx)
                .arg(mouseScrollTick->dy));
        m_itemDetailStack->setCurrentWidget(m_itemKeyReleasePage);
        return;
    }

    m_itemDetailStack->setCurrentWidget(m_itemNonePage);
}

QString SettingsWindow::describeActionItem(const ActionItem *item) const
{
    if (item == nullptr)
    {
        return "Unknown";
    }

    switch (item->kind())
    {
    case ActionItemKind::LaunchApp:
    {
        const auto *launch = static_cast<const AI_LaunchApp *>(item);
        if (launch->presetId == "custom")
        {
            const QString path = QString::fromStdString(launch->customTarget).trimmed();
            if (path.isEmpty())
            {
                return "Launch App: choose app";
            }
            const QString fileName = QFileInfo(path).fileName();
            return fileName.isEmpty() ? QString("Launch App: %1").arg(path) : QString("Launch App: %1").arg(fileName);
        }
        return QString("Launch App: %1").arg(launchPresetDisplayName(launch->presetId));
    }
    case ActionItemKind::Script:
    {
        const auto *script = static_cast<const AI_Script *>(item);
        const QString path = QString::fromStdString(script->filepath).trimmed();
        if (path.isEmpty())
        {
            return "Custom Script/App: choose file";
        }
        const QString fileName = QFileInfo(path).fileName();
        return fileName.isEmpty() ? QString("Custom Script/App: %1").arg(path) : QString("Custom Script/App: %1").arg(fileName);
    }
    case ActionItemKind::Delay:
        return QString("Delay: %1 ms").arg(static_cast<const AI_Delay *>(item)->durationMs);
    case ActionItemKind::Keystroke:
    {
        const auto *keystroke = static_cast<const AI_Keystroke *>(item);
        QStringList keys;
        if ((keystroke->modifiers & 0x0002) != 0)
            keys << "Ctrl";
        if ((keystroke->modifiers & 0x0001) != 0)
            keys << "Alt";
        if ((keystroke->modifiers & 0x0004) != 0)
            keys << "Shift";
        if ((keystroke->modifiers & 0x0008) != 0)
            keys << "Win";
        if (keystroke->keycode != 0)
            keys << keyDisplayName(keystroke->keycode);
        return keys.isEmpty() ? "Press Keystroke: choose keys" : QString("Press Keystroke: %1").arg(keys.join("+"));
    }
    case ActionItemKind::Menu:
    {
        const auto *menuItem = static_cast<const AI_Menu *>(item);
        for (const Menu &menu : m_menus)
        {
            if (menu.id() == menuItem->menuId)
            {
                return QString("Open Menu: %1").arg(QString::fromStdString(menu.name()));
            }
        }
        return "Open Menu: missing";
    }
    case ActionItemKind::Close:
        return "Close launcher";
    case ActionItemKind::MouseMove:
    {
        const auto *move = static_cast<const AI_MouseMove *>(item);
        return QString("Mouse Move: (%1, %2)").arg(move->x).arg(move->y);
    }
    case ActionItemKind::MouseButton:
    {
        const auto *button = static_cast<const AI_MouseButton *>(item);
        const char *name = "Left";
        if (button->button == 1)
        {
            name = "Right";
        }
        else if (button->button == 2)
        {
            name = "Middle";
        }
        QStringList keys;
        if ((button->modifiers & 0x0002) != 0)
            keys << "Ctrl";
        if ((button->modifiers & 0x0001) != 0)
            keys << "Alt";
        if ((button->modifiers & 0x0004) != 0)
            keys << "Shift";
        if ((button->modifiers & 0x0008) != 0)
            keys << "Win";
        keys << name;
        return QString("Mouse Button: %1").arg(keys.join("+"));
    }
    case ActionItemKind::MouseButtonRelease:
    {
        const auto *release = static_cast<const AI_MouseButtonRelease *>(item);
        const char *name = "Left";
        if (release->button == 1)
        {
            name = "Right";
        }
        else if (release->button == 2)
        {
            name = "Middle";
        }
        return QString("Mouse Button Release: %1").arg(name);
    }
    case ActionItemKind::MouseScroll:
    {
        const auto *scroll = static_cast<const AI_MouseScroll *>(item);
        QStringList keys;
        if ((scroll->modifiers & 0x0002) != 0)
            keys << "Ctrl";
        if ((scroll->modifiers & 0x0001) != 0)
            keys << "Alt";
        if ((scroll->modifiers & 0x0004) != 0)
            keys << "Shift";
        if ((scroll->modifiers & 0x0008) != 0)
            keys << "Win";
        QString label = QString("Mouse Scroll: dx=%1 dy=%2").arg(scroll->dx).arg(scroll->dy);
        if (!keys.isEmpty())
        {
            label += QString(" (%1)").arg(keys.join("+"));
        }
        if (scroll->holdDurationSec > 0.0f)
        {
            label += QString(" hold %1s @ %2s")
                         .arg(scroll->holdDurationSec, 0, 'f', 2)
                         .arg(scroll->intervalSec, 0, 'f', 3);
        }
        return label;
    }
    case ActionItemKind::MouseScrollRelease:
    {
        const auto *release = static_cast<const AI_MouseScrollRelease *>(item);
        return QString("Mouse Scroll Release (mods %1)").arg(release->modifiers);
    }
    case ActionItemKind::MouseScrollTick:
    {
        const auto *tick = static_cast<const AI_MouseScrollTick *>(item);
        return QString("Mouse Scroll Tick: dx=%1 dy=%2").arg(tick->dx).arg(tick->dy);
    }
    case ActionItemKind::Cancel:
    {
        const auto *cancel = static_cast<const AI_Cancel *>(item);
        switch (cancel->level)
        {
        case CancelLevel::Channel:
            return QString("Cancel Channel: %1").arg(cancel->channel);
        case CancelLevel::All:
            return "Cancel All";
        case CancelLevel::MostRecent:
        default:
            if (cancel->channel == 0)
            {
                return "Cancel Most Recent (any channel)";
            }
            return QString("Cancel Most Recent: channel %1").arg(cancel->channel);
        }
    }
    case ActionItemKind::NthRecent:
        return QString("Nth Recent: %1").arg(static_cast<const AI_NthRecent *>(item)->n);
    case ActionItemKind::NthFrequent:
        return QString("Nth Frequent: %1").arg(static_cast<const AI_NthFrequent *>(item)->n);
    case ActionItemKind::Socket:
    {
        const auto *socket = static_cast<const AI_Socket *>(item);
        const char *proto = "UDP";
        switch (socket->protocol)
        {
        case Platform::SocketProtocol::Tcp:
            proto = "TCP";
            break;
        case Platform::SocketProtocol::Http:
            proto = "HTTP";
            break;
        case Platform::SocketProtocol::WebSocket:
            proto = "WebSocket";
            break;
        case Platform::SocketProtocol::Udp:
        default:
            proto = "UDP";
            break;
        }
        const QString dst = QString::fromStdString(socket->outputDst).trimmed();
        if (dst.isEmpty())
        {
            return QString("Socket Send (%1): set destination").arg(proto);
        }
        return QString("Socket Send (%1): %2").arg(proto, dst);
    }
    case ActionItemKind::KeyRelease:
    {
        const auto *release = static_cast<const AI_KeyRelease *>(item);
        return QString("Key Release: %1").arg(keyDisplayName(release->keycode));
    }
    case ActionItemKind::Search:
    {
        const auto *search = static_cast<const AI_Search *>(item);
        QStringList filters;
        if (search->config.searchActions)
            filters << "Actions";
        if (search->config.searchPrograms)
            filters << "Programs";
        if (search->config.searchMenus)
            filters << "Menus";
        if (search->config.webSearch)
            filters << "Web";
        return filters.isEmpty() ? "Search Palette: no filters enabled"
                                 : QString("Search Palette: %1").arg(filters.join(", "));
    }
    default:
        return "Unsupported";
    }
}

QString SettingsWindow::launchPresetDisplayName(const std::string &presetId) const
{
    for (const LaunchPresetOption &option : kLaunchPresetOptions)
    {
        if (presetId == option.id)
        {
            return option.label;
        }
    }

    return "Custom App...";
}

QString SettingsWindow::launchPresetTarget(const std::string &presetId) const
{
    for (const LaunchPresetOption &option : kLaunchPresetOptions)
    {
        if (presetId == option.id)
        {
            return option.target;
        }
    }

    return {};
}

QString SettingsWindow::keyDisplayName(int vk) const
{
    if (vk >= 'A' && vk <= 'Z')
    {
        return QString(QChar(vk));
    }
    if (vk >= '0' && vk <= '9')
    {
        return QString(QChar(vk));
    }
    // VK_F1 (0x70) through VK_F24 (0x87)
    if (vk >= 0x70 && vk <= 0x87)
    {
        return QString("F%1").arg(vk - 0x6F);
    }
    if (vk >= 0x60 && vk <= 0x69)
    {
        return QString("Numpad %1").arg(vk - 0x60);
    }

    switch (vk)
    {
    case 0x0D:
        return "Enter";
    case 0x09:
        return "Tab";
    case 0x1B:
        return "Esc";
    case 0x20:
        return "Space";
    case 0x25:
        return "Left";
    case 0x26:
        return "Up";
    case 0x27:
        return "Right";
    case 0x28:
        return "Down";
    case 0x08:
        return "Backspace";
    case 0x2E:
        return "Delete";
    case 0x2D:
        return "Insert";
    case 0x24:
        return "Home";
    case 0x23:
        return "End";
    case 0x21:
        return "Page Up";
    case 0x22:
        return "Page Down";
    case 0x14:
        return "Caps Lock";
    case 0x90:
        return "Num Lock";
    case 0x91:
        return "Scroll Lock";
    case 0x2C:
        return "Print Screen";
    case 0x13:
        return "Pause";
    case 0x5D:
        return "Menu";
    // OEM / punctuation (US layout labels; Shift variants noted where useful)
    case 0xBA:
        return "; / :";
    case 0xBB:
        return "= / +";
    case 0xBC:
        return ", / <";
    case 0xBD:
        return "- / _";
    case 0xBE:
        return ". / >";
    case 0xBF:
        return "Slash / ?";
    case 0xC0:
        return "` / ~";
    case 0xDB:
        return "[ / {";
    case 0xDC:
        return "\\ / |";
    case 0xDD:
        return "] / }";
    case 0xDE:
        return "' / \"";
    // Numpad operators
    case 0x6A:
        return "Numpad *";
    case 0x6B:
        return "Numpad +";
    case 0x6D:
        return "Numpad -";
    case 0x6E:
        return "Numpad .";
    case 0x6F:
        return "Numpad /";
    // Media
    case 0xAD:
        return "Mute";
    case 0xAE:
        return "Volume Down";
    case 0xAF:
        return "Volume Up";
    case 0xB0:
        return "Next Track";
    case 0xB1:
        return "Previous Track";
    case 0xB2:
        return "Stop Media";
    case 0xB3:
        return "Play/Pause";
    case 0xB5:
        return "Media Select";
    // Browser / launch
    case 0xA6:
        return "Browser Back";
    case 0xA7:
        return "Browser Forward";
    case 0xA8:
        return "Browser Refresh";
    case 0xA9:
        return "Browser Stop";
    case 0xAA:
        return "Browser Search";
    case 0xAB:
        return "Browser Favorites";
    case 0xAC:
        return "Browser Home";
    case 0xB4:
        return "Launch Mail";
    case 0xB6:
        return "Launch App 1";
    case 0xB7:
        return "Launch App 2";
    default:
        return QString("Key %1").arg(vk);
    }
}

void SettingsWindow::populateLaunchPresetCombo()
{
    if (m_launchPresetCombo == nullptr)
    {
        return;
    }

    m_launchPresetCombo->clear();
    for (const LaunchPresetOption &option : kLaunchPresetOptions)
    {
        m_launchPresetCombo->addItem(option.label, option.id);
    }
}

void SettingsWindow::populateKeystrokeKeyCombo()
{
    fillKeystrokeKeyCombo(m_keystrokeKeyCombo, [this](int vk) { return keyDisplayName(vk); });
}

void SettingsWindow::setSelectedMenu(int index)
{
    if (index < 0 || index >= static_cast<int>(m_menus.size()))
    {
        return;
    }

    m_selectionKind = SelectionKind::Menu;
    {
        QSignalBlocker blocker(m_actionList);
        m_actionList->clearSelection();
        m_actionList->setCurrentRow(-1);
    }
    m_menuList->setCurrentRow(index);
    refreshEditors();
}

void SettingsWindow::setSelectedAction(int index)
{
    if (index < 0 || index >= static_cast<int>(m_actions.size()))
    {
        return;
    }

    if (m_selectionKind != SelectionKind::Action || m_actionList->currentRow() != index)
    {
        m_expandedActionItemIndices.clear();
    }

    m_selectionKind = SelectionKind::Action;
    {
        QSignalBlocker blocker(m_menuList);
        m_menuList->clearSelection();
        m_menuList->setCurrentRow(-1);
    }
    m_actionList->setCurrentRow(index);
    refreshEditors();
}

int SettingsWindow::currentMenuIndex() const
{
    return m_selectionKind == SelectionKind::Menu ? m_menuList->currentRow() : -1;
}

int SettingsWindow::currentActionIndex() const
{
    return m_selectionKind == SelectionKind::Action ? m_actionList->currentRow() : -1;
}

int SettingsWindow::currentActionItemIndex() const
{
    return m_currentActionItemIndex;
}

void SettingsWindow::deleteActionReferences(const std::string &actionId)
{
    for (Menu &menu : m_menus)
    {
        std::vector<std::string> keptIds;
        for (const std::string &slotActionId : menu.actionIds())
        {
            if (slotActionId != actionId)
            {
                keptIds.push_back(slotActionId);
            }
        }

        Menu replacement(menu.triggerMod(),
                         menu.triggerVk(),
                         menu.executeOnRelease(),
                         menu.exitOnAction(),
                         menu.centerMouseOnOpen(),
                         menu.restoreMouseOnClose(),
                         menu.deferUntilExit(),
                         menu.name(),
                         keptIds,
                         menu.id(),
                         menu.useLowLevelHook());
        replacement.setRice(menu.rice());
        menu = replacement;
    }
}

void SettingsWindow::clearMenuReferences(const std::string &menuId)
{
    for (Action &action : m_actions)
    {
        for (const auto &itemPtr : action.items())
        {
            auto *menuItem = dynamic_cast<AI_Menu *>(itemPtr.get());
            if (menuItem != nullptr && menuItem->menuId == menuId)
            {
                menuItem->menuId.clear();
            }
        }
    }
}

std::string SettingsWindow::makeUniqueActionId(const QString &seed) const
{
    QString base = slugify(seed, "action");
    QString candidate = base;
    int suffix = 2;

    while (true)
    {
        bool exists = false;
        for (const Action &action : m_actions)
        {
            if (action.id() == candidate.toStdString())
            {
                exists = true;
                break;
            }
        }
        if (!exists)
        {
            return candidate.toStdString();
        }
        candidate = QString("%1-%2").arg(base).arg(suffix++);
    }
}

std::string SettingsWindow::makeUniqueMenuId(const QString &seed) const
{
    QString base = slugify(seed, "menu");
    QString candidate = base;
    int suffix = 2;

    while (true)
    {
        bool exists = false;
        for (const Menu &menu : m_menus)
        {
            if (menu.id() == candidate.toStdString())
            {
                exists = true;
                break;
            }
        }
        if (!exists)
        {
            return candidate.toStdString();
        }
        candidate = QString("%1-%2").arg(base).arg(suffix++);
    }
}

bool SettingsWindow::validateWorkingCopy(QString &errorMessage) const
{
    std::vector<std::string> actionIds;
    for (const Action &action : m_actions)
    {
        if (action.id().empty())
        {
            errorMessage = "Every action must have a non-empty ID.";
            return false;
        }
        if (std::find(actionIds.begin(), actionIds.end(), action.id()) != actionIds.end())
        {
            errorMessage = "Action IDs must be unique.";
            return false;
        }
        actionIds.push_back(action.id());

        for (const auto &itemPtr : action.items())
        {
            if (itemPtr == nullptr)
            {
                continue;
            }

            if (itemPtr->kind() == ActionItemKind::Script)
            {
                const auto *script = static_cast<const AI_Script *>(itemPtr.get());
                if (QString::fromStdString(script->filepath).trimmed().isEmpty())
                {
                    errorMessage = QString("Advanced script/app item in '%1' has an empty path.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::LaunchApp)
            {
                const auto *launch = static_cast<const AI_LaunchApp *>(itemPtr.get());
                if (launch->presetId.empty())
                {
                    errorMessage = QString("Launch App item in '%1' is missing its preset.").arg(QString::fromStdString(action.name()));
                    return false;
                }
                if (launch->presetId == "custom" && QString::fromStdString(launch->customTarget).trimmed().isEmpty())
                {
                    errorMessage = QString("Launch App item in '%1' needs a custom app path.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::Delay)
            {
                const auto *delay = static_cast<const AI_Delay *>(itemPtr.get());
                if (delay->durationMs < 0)
                {
                    errorMessage = QString("Delay item in '%1' must be non-negative.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::Keystroke)
            {
                const auto *keystroke = static_cast<const AI_Keystroke *>(itemPtr.get());
                if (keystroke->keycode == 0)
                {
                    errorMessage = QString("Press Keystroke item in '%1' needs a main key.").arg(QString::fromStdString(action.name()));
                    return false;
                }
                if (keystroke->holdDurationSec < 0.0f)
                {
                    errorMessage = QString("Press Keystroke item in '%1' has an invalid hold time.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::Menu)
            {
                const auto *menuItem = static_cast<const AI_Menu *>(itemPtr.get());
                bool foundMenu = false;
                for (const Menu &menu : m_menus)
                {
                    if (menu.id() == menuItem->menuId)
                    {
                        foundMenu = true;
                        break;
                    }
                }
                if (!foundMenu)
                {
                    errorMessage = QString("Menu action '%1' targets a missing menu.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::MouseButton)
            {
                const auto *button = static_cast<const AI_MouseButton *>(itemPtr.get());
                if (button->button < 0 || button->button > 2)
                {
                    errorMessage = QString("Mouse Button item in '%1' has an invalid button.").arg(QString::fromStdString(action.name()));
                    return false;
                }
                if (button->holdDurationSec < 0.0f)
                {
                    errorMessage = QString("Mouse Button item in '%1' has an invalid hold time.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::MouseButtonRelease)
            {
                const auto *release = static_cast<const AI_MouseButtonRelease *>(itemPtr.get());
                if (release->button < 0 || release->button > 2)
                {
                    errorMessage = QString("Mouse Button Release item in '%1' has an invalid button.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::MouseScroll)
            {
                const auto *scroll = static_cast<const AI_MouseScroll *>(itemPtr.get());
                if (scroll->holdDurationSec < 0.0f)
                {
                    errorMessage = QString("Mouse Scroll item in '%1' has an invalid hold time.").arg(QString::fromStdString(action.name()));
                    return false;
                }
                if (scroll->intervalSec < 0.001f)
                {
                    errorMessage = QString("Mouse Scroll item in '%1' has an invalid tick interval.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::NthRecent)
            {
                if (static_cast<const AI_NthRecent *>(itemPtr.get())->n < 1)
                {
                    errorMessage = QString("Nth Recent item in '%1' must be >= 1.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::NthFrequent)
            {
                if (static_cast<const AI_NthFrequent *>(itemPtr.get())->n < 1)
                {
                    errorMessage = QString("Nth Frequent item in '%1' must be >= 1.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::Socket)
            {
                const auto *socket = static_cast<const AI_Socket *>(itemPtr.get());
                const QString destination = QString::fromStdString(socket->outputDst).trimmed();
                if (destination.isEmpty())
                {
                    errorMessage = QString("Socket Send item in '%1' needs a destination.").arg(QString::fromStdString(action.name()));
                    return false;
                }
                const bool needsUrl = socket->protocol == Platform::SocketProtocol::Http
                    || socket->protocol == Platform::SocketProtocol::WebSocket;
                if (needsUrl)
                {
                    const QString lower = destination.toLower();
                    const bool okHttp = socket->protocol == Platform::SocketProtocol::Http
                        && (lower.startsWith("http://") || lower.startsWith("https://"));
                    const bool okWs = socket->protocol == Platform::SocketProtocol::WebSocket
                        && (lower.startsWith("ws://") || lower.startsWith("wss://"));
                    if (!okHttp && !okWs)
                    {
                        errorMessage = QString(
                            "Socket Send item in '%1' needs a full URL "
                            "(http(s):// for HTTP, ws(s):// for WebSocket).")
                                           .arg(QString::fromStdString(action.name()));
                        return false;
                    }
                }
                else if (!destination.contains(':'))
                {
                    errorMessage = QString(
                        "Socket Send item in '%1' needs host:port for UDP/TCP.")
                                       .arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::Search)
            {
                const auto *search = static_cast<const AI_Search *>(itemPtr.get());
                if (!search->config.searchActions && !search->config.searchPrograms
                    && !search->config.searchMenus && !search->config.webSearch)
                {
                    errorMessage = QString("Search Palette item in '%1' needs at least one filter enabled.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
            else if (itemPtr->kind() == ActionItemKind::KeyRelease)
            {
                if (static_cast<const AI_KeyRelease *>(itemPtr.get())->keycode == 0)
                {
                    errorMessage = QString("Key Release item in '%1' needs a main key.").arg(QString::fromStdString(action.name()));
                    return false;
                }
            }
        }
    }

    std::vector<std::string> menuIds;
    for (int menuIndex = 0; menuIndex < static_cast<int>(m_menus.size()); ++menuIndex)
    {
        const Menu &menu = m_menus[menuIndex];
        if (menu.id().empty())
        {
            errorMessage = "Every menu must have a non-empty ID.";
            return false;
        }
        if (std::find(menuIds.begin(), menuIds.end(), menu.id()) != menuIds.end())
        {
            errorMessage = "Menu IDs must be unique.";
            return false;
        }
        menuIds.push_back(menu.id());

        if (menu.triggerVk() != 0)
        {
            for (int otherIndex = 0; otherIndex < menuIndex; ++otherIndex)
            {
                const Menu &other = m_menus[otherIndex];
                if (other.triggerVk() == menu.triggerVk() && other.triggerMod() == menu.triggerMod())
                {
                    errorMessage = QString("Menus '%1' and '%2' share the same trigger keystroke.")
                                       .arg(QString::fromStdString(other.name()))
                                       .arg(QString::fromStdString(menu.name()));
                    return false;
                }
            }
        }

        for (const std::string &actionId : menu.actionIds())
        {
            if (std::find(actionIds.begin(), actionIds.end(), actionId) == actionIds.end())
            {
                errorMessage = QString("Menu '%1' references a missing action.").arg(QString::fromStdString(menu.name()));
                return false;
            }
        }
    }

    return true;
}
