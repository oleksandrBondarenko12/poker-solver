#include "gto_strategy_explorer.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStyle>
#include <QTableWidget>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

namespace {

class StackedActionBar : public QWidget {
public:
    StackedActionBar(QList<double> freqs, QList<QColor> colors, QStringList names, QWidget *parent = nullptr)
        : QWidget(parent), freqs_(std::move(freqs)), colors_(std::move(colors)), names_(std::move(names)) {
        setFixedHeight(12);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        QStringList tips;
        double sum = 0.0;
        for (double f : freqs_) sum += f;
        for (int i = 0; i < freqs_.size() && i < names_.size(); ++i) {
            double pct = (sum > 1e-9) ? (freqs_[i] / sum) * 100.0 : 0.0;
            tips.append(QString("%1: %2%").arg(names_[i]).arg(pct, 0, 'f', 1));
        }
        setToolTip(tips.join("  |  "));
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        QRect r = rect();
        QPainterPath clipPath;
        clipPath.addRoundedRect(r, 5, 5);
        painter.setClipPath(clipPath);
        painter.fillRect(r, QColor("#111827"));

        double total = 0.0;
        for (double f : freqs_) total += std::max(0.0, f);
        if (total <= 1e-9 || freqs_.size() != colors_.size()) {
            return;
        }

        int x = 0;
        for (int i = 0; i < freqs_.size(); ++i) {
            double f = std::max(0.0, freqs_[i]);
            if (f <= 0.0) continue;
            int w = static_cast<int>(std::round((f / total) * r.width()));
            if (i == freqs_.size() - 1) {
                w = r.width() - x;
            }
            if (w > 0) {
                painter.fillRect(QRect(x, 0, w, r.height()), colors_[i]);
                x += w;
            }
        }
    }

private:
    QList<double> freqs_;
    QList<QColor> colors_;
    QStringList names_;
};

static bool isComboBlockedByBoard(const QString& c1, const QString& c2, const std::vector<std::string>& board_cards) {
    const QString lc1 = c1.toLower();
    const QString lc2 = c2.toLower();
    for (const auto& bc : board_cards) {
        const QString qbc = QString::fromStdString(bc).toLower();
        if (lc1 == qbc || lc2 == qbc) {
            return true;
        }
    }
    return false;
}

static QString canonicalHandCategory(const QString& hand_str) {
    if (hand_str.length() < 4) return {};
    const QString ranks = "AKQJT98765432";
    QString rank1 = hand_str.mid(0, 1).toUpper();
    QString suit1 = hand_str.mid(1, 1).toLower();
    QString rank2 = hand_str.mid(2, 1).toUpper();
    QString suit2 = hand_str.mid(3, 1).toLower();

    int r1 = ranks.indexOf(rank1);
    int r2 = ranks.indexOf(rank2);
    if (r1 < 0 || r2 < 0) return {};
    if (r1 > r2) {
        std::swap(rank1, rank2);
        std::swap(suit1, suit2);
    }
    if (rank1 == rank2) return rank1 + rank2;
    if (suit1 == suit2) return rank1 + rank2 + "s";
    return rank1 + rank2 + "o";
}

static void extractActionInfo(const nlohmann::json& node,
                              const nlohmann::json& strat_matrix,
                              QStringList& action_names,
                              QList<QColor>& action_colors) {
    action_names.clear();
    action_colors.clear();

    int num_strat_actions = 0;
    if (!strat_matrix.empty() && strat_matrix[0].is_array()) {
        num_strat_actions = static_cast<int>(strat_matrix[0].size());
    }

    if (node.contains("actions") && node["actions"].is_array() && !node["actions"].empty()) {
        int total = static_cast<int>(node["actions"].size());
        for (int a = 0; a < total; ++a) {
            QString qAct = QString::fromStdString(node["actions"][a].get<std::string>());
            action_names.append(qAct);
            action_colors.append(StrategyExplorer::getActionColor(qAct, a, total));
        }
    } else if (node.contains("children") && node["children"].is_array() && !node["children"].empty()) {
        int total = static_cast<int>(node["children"].size());
        for (int a = 0; a < total; ++a) {
            QString qAct = QString::fromStdString(node["children"][a].value("action", "ACTION"));
            action_names.append(qAct);
            action_colors.append(StrategyExplorer::getActionColor(qAct, a, total));
        }
    }

    if (action_names.size() != num_strat_actions && num_strat_actions > 0) {
        action_names.clear();
        action_colors.clear();
        for (int a = 0; a < num_strat_actions; ++a) {
            QString name;
            if (num_strat_actions == 2) {
                name = (a == 0) ? "CHECK" : "BET";
            } else if (num_strat_actions == 3) {
                name = (a == 0) ? "FOLD" : (a == 1 ? "CALL" : "RAISE");
            } else {
                name = (a == 0) ? "CHECK/FOLD" : QString("ACTION %1").arg(a);
            }
            action_names.append(name);
            action_colors.append(StrategyExplorer::getActionColor(name, a, num_strat_actions));
        }
    }
}

enum MatrixRoles {
    kFreqsRole = Qt::UserRole + 1,
    kColorsRole = Qt::UserRole + 2,
    kEvRole = Qt::UserRole + 3,
    kEvColorRole = Qt::UserRole + 4,
    kInRangeRole = Qt::UserRole + 5,
    kHasStrategyRole = Qt::UserRole + 6,
    kHasEvRole = Qt::UserRole + 7
};

} // namespace

// ============================================================================
// Helper Methods
// ============================================================================

QColor StrategyExplorer::getActionColor(const QString& action_name, int action_index, int total_actions) {
    QString act = action_name.trimmed().toUpper();
    if (act == "FOLD" || act == "F") {
        return QColor("#64748B"); // Cool slate (distinct from UI active blue)
    }
    if (act == "CHECK" || act == "C" || act == "X") {
        return QColor("#10B981"); // Emerald green
    }
    if (act == "CALL") {
        return QColor("#14B8A6"); // Teal
    }
    if (act.startsWith("BET") || act.startsWith("B")) {
        static const std::vector<const char*> betRamp = {
            "#F59E0B", "#F97316", "#EF4444", "#DC2626", "#991B1B"
        };
        if (total_actions > 2 && action_index == total_actions - 1) {
            return QColor("#DC2626"); // Largest bet / all-in
        }
        int idx = std::max(0, action_index - 1);
        return QColor(betRamp[std::min(idx, static_cast<int>(betRamp.size()) - 1)]);
    }
    if (act.startsWith("RAISE") || act.startsWith("R")) {
        static const std::vector<const char*> raiseRamp = {
            "#8B5CF6", "#A855F7", "#EC4899", "#DC2626"
        };
        if (total_actions > 2 && action_index == total_actions - 1) {
            return QColor("#DC2626"); // Max raise / all-in
        }
        int idx = std::max(0, action_index - 2);
        return QColor(raiseRamp[std::min(idx, static_cast<int>(raiseRamp.size()) - 1)]);
    }

    static const std::vector<const char*> palette = {
        "#10B981", "#64748B", "#F59E0B", "#EF4444", "#8B5CF6", "#EC4899", "#14B8A6"
    };
    return QColor(palette[action_index % palette.size()]);
}

QColor StrategyExplorer::computeEvColor(double ev, double min_ev, double max_ev) {
    const QColor neutral(51, 65, 85);   // #334155 slate
    const QColor positive(16, 185, 129); // #10B981 emerald
    const QColor negative(220, 38, 38);  // #DC2626 crimson

    if (ev >= 0.0) {
        double denom = std::max(0.05, max_ev);
        double t = std::clamp(ev / denom, 0.0, 1.0);
        return QColor::fromRgbF(
            neutral.redF() + (positive.redF() - neutral.redF()) * t,
            neutral.greenF() + (positive.greenF() - neutral.greenF()) * t,
            neutral.blueF() + (positive.blueF() - neutral.blueF()) * t
        );
    }
    double denom = std::max(0.05, -min_ev);
    double t = std::clamp((-ev) / denom, 0.0, 1.0);
    return QColor::fromRgbF(
        neutral.redF() + (negative.redF() - neutral.redF()) * t,
        neutral.greenF() + (negative.greenF() - neutral.greenF()) * t,
        neutral.blueF() + (negative.blueF() - neutral.blueF()) * t
    );
}

QString StrategyExplorer::formatCardHtml(const QString& card_str) {
    if (card_str.length() < 2) return card_str;
    QString rank = card_str.left(card_str.length() - 1).toUpper();
    QChar suit_char = card_str.right(1).at(0).toLower();

    QString suit_sym;
    QString suit_color;
    if (suit_char == 's') {
        suit_sym = "♠";
        suit_color = "#E5E7EB";
    } else if (suit_char == 'h') {
        suit_sym = "♥";
        suit_color = "#EF4444";
    } else if (suit_char == 'd') {
        suit_sym = "♦";
        suit_color = "#38BDF8";
    } else if (suit_char == 'c') {
        suit_sym = "♣";
        suit_color = "#34D399";
    } else {
        suit_sym = QString(suit_char);
        suit_color = "#9CA3AF";
    }

    return QString("<span style=\"background-color: #1F2937; padding: 2px 7px; border-radius: 4px; font-weight: bold; font-family: monospace; border: 1px solid #374151;\">"
                   "<span style=\"color: #F9FAFB;\">%1</span><span style=\"color: %2; font-size: 13px;\">%3</span></span>")
        .arg(rank, suit_color, suit_sym);
}

QString StrategyExplorer::formatCardPlain(const QString& card_str) {
    if (card_str.length() < 2) return card_str;
    QString rank = card_str.left(card_str.length() - 1).toUpper();
    QChar suit_char = card_str.right(1).at(0).toLower();

    QString suit_sym;
    if (suit_char == 's') suit_sym = "♠";
    else if (suit_char == 'h') suit_sym = "♥";
    else if (suit_char == 'd') suit_sym = "♦";
    else if (suit_char == 'c') suit_sym = "♣";
    else suit_sym = QString(suit_char);

    return rank + suit_sym;
}

// ============================================================================
// StrategyItemDelegate Implementation
// ============================================================================

void StrategyItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    QRect rect = option.rect;
    bool isInRange = index.data(kInRangeRole).toBool();
    bool hasStrategy = index.data(kHasStrategyRole).toBool();
    QString text = index.data(Qt::DisplayRole).toString();

    if (!isInRange) {
        painter->fillRect(rect, QColor("#161E2E"));
        painter->setPen(QColor("#4B5563"));
        QFont f = painter->font();
        f.setPointSize(9);
        f.setBold(false);
        painter->setFont(f);
        painter->drawText(rect, Qt::AlignCenter, text);
    } else if (!hasStrategy) {
        // Non-acting perspective or node without strategy: render neutral range presence
        painter->fillRect(rect, QColor("#1E3A5F"));
        QFont f = painter->font();
        f.setPointSize(9);
        f.setBold(true);
        painter->setFont(f);
        painter->setPen(QColor("#E5E7EB"));
        painter->drawText(rect, Qt::AlignCenter, text);
    } else if (view_mode_ == ViewMode::kEv) {
        QVariant evColorVar = index.data(kEvColorRole);
        QColor evColor = evColorVar.isValid() ? evColorVar.value<QColor>() : QColor("#334155");
        painter->fillRect(rect, evColor);

        bool hasEv = index.data(kHasEvRole).toBool();
        double ev = index.data(kEvRole).toDouble();
        QString evStr = hasEv ? ((ev >= 0 ? "+" : "") + QString::number(ev, 'f', 1)) : "—";

        QFont f = painter->font();
        f.setPointSize(8);
        f.setBold(true);
        painter->setFont(f);

        painter->setPen(QColor(0, 0, 0, 190));
        painter->drawText(rect.adjusted(1, 1, 0, -rect.height() / 2), Qt::AlignCenter, text);
        painter->setPen(QColor("#FFFFFF"));
        painter->drawText(rect.adjusted(0, 0, 0, -rect.height() / 2), Qt::AlignCenter, text);

        f.setPointSize(7);
        f.setBold(false);
        painter->setFont(f);
        painter->setPen(QColor(0, 0, 0, 190));
        painter->drawText(rect.adjusted(1, rect.height() / 2 + 1, 0, 0), Qt::AlignCenter, evStr);
        painter->setPen(QColor("#E5E7EB"));
        painter->drawText(rect.adjusted(0, rect.height() / 2, 0, 0), Qt::AlignCenter, evStr);
    } else {
        painter->fillRect(rect, QColor("#374151"));

        QVariant freqsVar = index.data(kFreqsRole);
        QVariant colorsVar = index.data(kColorsRole);
        double filteredShare = 1.0;

        if (freqsVar.isValid() && colorsVar.isValid()) {
            QList<QVariant> freqs = freqsVar.toList();
            QList<QVariant> colors = colorsVar.toList();

            double total_freq = 0.0;
            for (const QVariant& f : freqs) total_freq += f.toDouble();

            if (total_freq > 0.0001 && freqs.size() == colors.size()) {
                if (filtered_action_index_ >= 0 && filtered_action_index_ < freqs.size()) {
                    filteredShare = freqs[filtered_action_index_].toDouble() / total_freq;
                }
                int current_x = rect.x();
                for (int i = 0; i < freqs.size(); ++i) {
                    double freq = freqs[i].toDouble();
                    if (freq <= 0.0) continue;

                    int width = static_cast<int>(std::round((freq / total_freq) * rect.width()));
                    if (i == freqs.size() - 1) {
                        width = rect.x() + rect.width() - current_x;
                    }
                    if (width > 0) {
                        QColor sliceColor = colors[i].value<QColor>();
                        if (filtered_action_index_ >= 0 && i != filtered_action_index_) {
                            sliceColor = sliceColor.darker(280);
                        }
                        QRect barRect(current_x, rect.y(), width, rect.height());
                        painter->fillRect(barRect, sliceColor);
                        current_x += width;
                    }
                }
            }
        }

        QColor textColor = (filtered_action_index_ >= 0 && filteredShare < 0.01)
                               ? QColor(255, 255, 255, 115)
                               : QColor("#FFFFFF");

        if (view_mode_ == ViewMode::kStrategyAndEv) {
            bool hasEv = index.data(kHasEvRole).toBool();
            double ev = index.data(kEvRole).toDouble();
            QString evStr = hasEv ? ((ev >= 0 ? "+" : "") + QString::number(ev, 'f', 1)) : "—";

            QFont f = painter->font();
            f.setPointSize(8);
            f.setBold(true);
            painter->setFont(f);

            painter->setPen(QColor(0, 0, 0, 200));
            painter->drawText(rect.adjusted(1, 1, 0, -rect.height() / 2), Qt::AlignCenter, text);
            painter->setPen(textColor);
            painter->drawText(rect.adjusted(0, 0, 0, -rect.height() / 2), Qt::AlignCenter, text);

            f.setPointSize(7);
            f.setBold(false);
            painter->setFont(f);
            painter->setPen(QColor(0, 0, 0, 200));
            painter->drawText(rect.adjusted(1, rect.height() / 2 + 1, 0, 0), Qt::AlignCenter, evStr);
            painter->setPen(QColor("#F3F4F6"));
            painter->drawText(rect.adjusted(0, rect.height() / 2, 0, 0), Qt::AlignCenter, evStr);
        } else {
            QFont f = painter->font();
            f.setPointSize(9);
            f.setBold(true);
            painter->setFont(f);

            painter->setPen(QColor(0, 0, 0, 190));
            painter->drawText(rect.adjusted(1, 1, 1, 1), Qt::AlignCenter, text);
            painter->setPen(textColor);
            painter->drawText(rect, Qt::AlignCenter, text);
        }
    }

    // Grid outline
    painter->setPen(QColor("#111827"));
    painter->drawRect(rect);

    if (option.state & QStyle::State_Selected) {
        painter->setPen(QPen(QColor("#F59E0B"), 2));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(rect.adjusted(1, 1, -2, -2));
    }

    painter->restore();
}

// ============================================================================
// StrategyExplorer Implementation
// ============================================================================

void StrategyExplorer::setDynamicProperty(QWidget* w, const char* name, const QVariant& value) {
    if (!w) return;
    w->setProperty(name, value);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

void StrategyExplorer::clearLayout(QLayout* layout) {
    if (!layout) return;
    QLayoutItem *item;
    while ((item = layout->takeAt(0)) != nullptr) {
        if (item->layout()) {
            clearLayout(item->layout());
            delete item->layout();
        }
        if (item->widget()) {
            delete item->widget();
        }
        delete item;
    }
}

StrategyExplorer::StrategyExplorer(std::shared_ptr<const nlohmann::json> strategy_data, QWidget *parent)
    : QDialog(parent), strategy_data_(std::move(strategy_data))
{
    setWindowTitle("Poker Solver — Strategy Explorer");
    setMinimumSize(1180, 780);
    resize(1320, 860);

    if (strategy_data_ && strategy_data_->contains("metadata") &&
        (*strategy_data_)["metadata"].contains("initial_board")) {
        for (const auto& c : (*strategy_data_)["metadata"]["initial_board"]) {
            initial_board_.push_back(c.get<std::string>());
        }
    } else if (strategy_data_ && strategy_data_->contains("board") &&
               (*strategy_data_)["board"].is_array()) {
        for (const auto& c : (*strategy_data_)["board"]) {
            initial_board_.push_back(c.get<std::string>());
        }
    }

    setupUI();

    if (gameTreeWidget->topLevelItemCount() > 0) {
        QTreeWidgetItem* rootItem = gameTreeWidget->topLevelItem(0);
        gameTreeWidget->setCurrentItem(rootItem);
        onNodeSelected(rootItem, 0);
    }
}

StrategyExplorer::StrategyExplorer(const nlohmann::json& strategy_data, QWidget *parent)
    : StrategyExplorer(std::make_shared<const nlohmann::json>(strategy_data), parent) {}

StrategyExplorer::~StrategyExplorer() = default;

void StrategyExplorer::setupUI() {
    QHBoxLayout *mainLayout = new QHBoxLayout(this);
    mainLayout->setContentsMargins(16, 16, 16, 16);
    mainLayout->setSpacing(14);

    // ========================================================================
    // LEFT PANEL: Header & Game Tree
    // ========================================================================
    QWidget *leftWidget = new QWidget;
    leftWidget->setMinimumWidth(300);
    leftWidget->setMaximumWidth(390);
    QVBoxLayout *leftLayout = new QVBoxLayout(leftWidget);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(12);

    QFrame *headerFrame = new QFrame;
    headerFrame->setObjectName("cardPanel");
    QVBoxLayout *headerLayout = new QVBoxLayout(headerFrame);
    headerLayout->setContentsMargins(12, 12, 12, 12);
    headerLayout->setSpacing(8);

    QLabel *headerTitle = new QLabel("BOARD & STATE");
    headerTitle->setObjectName("sectionTitle");
    headerLayout->addWidget(headerTitle);

    boardCardsLabel = new QLabel;
    boardCardsLabel->setTextFormat(Qt::RichText);
    boardCardsLabel->setStyleSheet("font-size: 14px; margin: 2px 0;");
    headerLayout->addWidget(boardCardsLabel);

    nodeInfoLabel = new QLabel("Active: OOP Decision");
    nodeInfoLabel->setWordWrap(true);
    nodeInfoLabel->setStyleSheet("font-size: 12px; font-weight: 600; color: #E5E7EB;");
    headerLayout->addWidget(nodeInfoLabel);

    potLabel = new QLabel("Pot: 0.0");
    potLabel->setObjectName("mutedLabel");
    headerLayout->addWidget(potLabel);

    leftLayout->addWidget(headerFrame);

    QFrame *gameTreeFrame = new QFrame;
    gameTreeFrame->setObjectName("cardPanel");
    QVBoxLayout *gameTreeLayout = new QVBoxLayout(gameTreeFrame);
    gameTreeLayout->setContentsMargins(12, 12, 12, 12);
    gameTreeLayout->setSpacing(8);

    QLabel *gameTreeTitle = new QLabel("GAME TREE (↑↓←→ supported)");
    gameTreeTitle->setObjectName("sectionTitle");
    gameTreeLayout->addWidget(gameTreeTitle);

    gameTreeWidget = new QTreeWidget;
    gameTreeWidget->setHeaderHidden(true);
    gameTreeWidget->setStyleSheet("font-family: monospace; font-size: 11px;");

    if (strategy_data_ && !strategy_data_->is_null()) {
        buildGameTreeUI(*strategy_data_, nullptr);
    }
    connect(gameTreeWidget, &QTreeWidget::itemExpanded, this, &StrategyExplorer::onItemExpanded);
    connect(gameTreeWidget, &QTreeWidget::itemClicked, this, &StrategyExplorer::onNodeSelected);
    connect(gameTreeWidget, &QTreeWidget::currentItemChanged, this, &StrategyExplorer::onCurrentTreeItemChanged);

    gameTreeLayout->addWidget(gameTreeWidget);
    leftLayout->addWidget(gameTreeFrame, 1);

    mainLayout->addWidget(leftWidget);

    // ========================================================================
    // RIGHT PANEL: Breadcrumbs, Controls, Runout Picker, Summary, Matrix, Inspector
    // ========================================================================
    QWidget *rightWidget = new QWidget;
    QVBoxLayout *rightLayout = new QVBoxLayout(rightWidget);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(10);

    // Breadcrumb Navigation Bar
    QFrame *breadcrumbFrame = new QFrame;
    breadcrumbFrame->setObjectName("cardPanel");
    QHBoxLayout *breadcrumbOuter = new QHBoxLayout(breadcrumbFrame);
    breadcrumbOuter->setContentsMargins(10, 6, 10, 6);
    breadcrumbOuter->setSpacing(6);

    QLabel *pathTitle = new QLabel("PATH:");
    pathTitle->setObjectName("sectionTitle");
    breadcrumbOuter->addWidget(pathTitle);

    breadcrumbLayout = new QHBoxLayout;
    breadcrumbLayout->setContentsMargins(0, 0, 0, 0);
    breadcrumbLayout->setSpacing(4);
    breadcrumbOuter->addLayout(breadcrumbLayout);
    breadcrumbOuter->addStretch();
    rightLayout->addWidget(breadcrumbFrame);

    // Controls Toolbar Frame
    QFrame *toolbarFrame = new QFrame;
    toolbarFrame->setObjectName("cardPanel");
    QHBoxLayout *toolbarLayout = new QHBoxLayout(toolbarFrame);
    toolbarLayout->setContentsMargins(12, 8, 12, 8);
    toolbarLayout->setSpacing(8);

    QLabel *modeLabel = new QLabel("View:");
    modeLabel->setObjectName("sectionTitle");
    toolbarLayout->addWidget(modeLabel);

    btnStrategy = new QPushButton("Strategy");
    btnEvStrategy = new QPushButton("EV + Strategy");
    btnEv = new QPushButton("EV Heatmap");
    btnStrategy->setProperty("compact", true);
    btnEvStrategy->setProperty("compact", true);
    btnEv->setProperty("compact", true);

    connect(btnStrategy, &QPushButton::clicked, this, [this]() { onViewModeChanged(ViewMode::kStrategy); });
    connect(btnEvStrategy, &QPushButton::clicked, this, [this]() { onViewModeChanged(ViewMode::kStrategyAndEv); });
    connect(btnEv, &QPushButton::clicked, this, [this]() { onViewModeChanged(ViewMode::kEv); });

    toolbarLayout->addWidget(btnStrategy);
    toolbarLayout->addWidget(btnEvStrategy);
    toolbarLayout->addWidget(btnEv);

    toolbarLayout->addSpacing(14);

    QLabel *rangeLabel = new QLabel("Perspective:");
    rangeLabel->setObjectName("sectionTitle");
    toolbarLayout->addWidget(rangeLabel);

    btnPlayerOOP = new QPushButton("OOP (P1)");
    btnPlayerIP = new QPushButton("IP (P0)");
    btnPlayerOOP->setProperty("compact", true);
    btnPlayerIP->setProperty("compact", true);

    connect(btnPlayerOOP, &QPushButton::clicked, this, [this]() { onPlayerRangeToggled(1); });
    connect(btnPlayerIP, &QPushButton::clicked, this, [this]() { onPlayerRangeToggled(0); });

    toolbarLayout->addWidget(btnPlayerOOP);
    toolbarLayout->addWidget(btnPlayerIP);
    toolbarLayout->addStretch();

    // EV Legend (visible in EV / EV + Strategy modes)
    evLegendFrame = new QFrame;
    QHBoxLayout *evLegendLayout = new QHBoxLayout(evLegendFrame);
    evLegendLayout->setContentsMargins(0, 0, 0, 0);
    evLegendLayout->setSpacing(6);

    evMinLabel = new QLabel("-0.0");
    evMinLabel->setStyleSheet("color: #FCA5A5; font-size: 11px; font-weight: 600;");
    QFrame *evGradient = new QFrame;
    evGradient->setFixedSize(90, 10);
    evGradient->setStyleSheet(
        "background: qlineargradient(x1:0, y1:0, x2:1, y2:0, "
        "stop:0 #DC2626, stop:0.5 #334155, stop:1 #10B981); "
        "border-radius: 3px; border: 1px solid #4B5563;");
    evMaxLabel = new QLabel("+0.0");
    evMaxLabel->setStyleSheet("color: #6EE7B7; font-size: 11px; font-weight: 600;");

    evLegendLayout->addWidget(new QLabel("EV:"));
    evLegendLayout->addWidget(evMinLabel);
    evLegendLayout->addWidget(evGradient);
    evLegendLayout->addWidget(evMaxLabel);
    toolbarLayout->addWidget(evLegendFrame);

    rightLayout->addWidget(toolbarFrame);

    // Visual Runout Picker Strip (shown at or beneath Chance nodes)
    runoutFrame = new QFrame;
    runoutFrame->setObjectName("cardPanel");
    runoutFrame->setVisible(false);
    QHBoxLayout *runoutOuter = new QHBoxLayout(runoutFrame);
    runoutOuter->setContentsMargins(10, 6, 10, 6);
    runoutOuter->setSpacing(8);

    QLabel *runoutTitle = new QLabel("RUNOUT:");
    runoutTitle->setObjectName("sectionTitle");
    runoutOuter->addWidget(runoutTitle);

    QScrollArea *runoutScroll = new QScrollArea;
    runoutScroll->setWidgetResizable(true);
    runoutScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    runoutScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    runoutScroll->setFixedHeight(40);

    QWidget *runoutHost = new QWidget;
    runoutHost->setStyleSheet("background-color: transparent;");
    runoutCardsLayout = new QHBoxLayout(runoutHost);
    runoutCardsLayout->setContentsMargins(0, 0, 0, 0);
    runoutCardsLayout->setSpacing(4);
    runoutScroll->setWidget(runoutHost);

    runoutOuter->addWidget(runoutScroll, 1);
    rightLayout->addWidget(runoutFrame);

    // Rough Strategy / Range Breakdown Panel
    QFrame *roughStrategyFrame = new QFrame;
    roughStrategyFrame->setObjectName("cardPanel");
    roughContainerLayout = new QVBoxLayout(roughStrategyFrame);
    roughContainerLayout->setContentsMargins(12, 10, 12, 10);
    roughContainerLayout->setSpacing(8);

    QHBoxLayout *roughHeaderRow = new QHBoxLayout;
    QLabel *roughTitle = new QLabel("RANGE ACTION SUMMARY (Click action to filter matrix)");
    roughTitle->setObjectName("sectionTitle");
    roughHeaderRow->addWidget(roughTitle);
    roughHeaderRow->addStretch();
    roughContainerLayout->addLayout(roughHeaderRow);

    stackedBarHost = new QWidget;
    stackedBarHost->setStyleSheet("background-color: transparent;");
    QVBoxLayout *stackedHostLayout = new QVBoxLayout(stackedBarHost);
    stackedHostLayout->setContentsMargins(0, 0, 0, 0);
    roughContainerLayout->addWidget(stackedBarHost);

    roughStrategyLayout = new QGridLayout;
    roughStrategyLayout->setSpacing(8);
    roughContainerLayout->addLayout(roughStrategyLayout);

    rightLayout->addWidget(roughStrategyFrame);

    // Splitter between 13x13 matrix and Combo Inspector
    QSplitter *centerSplitter = new QSplitter(Qt::Horizontal);
    centerSplitter->setChildrenCollapsible(false);

    // 13x13 Matrix Container
    QFrame *matrixFrame = new QFrame;
    matrixFrame->setObjectName("cardPanel");
    QVBoxLayout *matrixFrameLayout = new QVBoxLayout(matrixFrame);
    matrixFrameLayout->setContentsMargins(8, 8, 8, 8);
    matrixFrameLayout->setSpacing(6);

    QLabel *matrixTitle = new QLabel("13×13 STRATEGY MATRIX (Hover to preview • Click to pin)");
    matrixTitle->setObjectName("sectionTitle");
    matrixFrameLayout->addWidget(matrixTitle);

    handMatrix = new QTableWidget(13, 13);
    handMatrix->horizontalHeader()->setVisible(false);
    handMatrix->verticalHeader()->setVisible(false);
    handMatrix->setEditTriggers(QAbstractItemView::NoEditTriggers);
    handMatrix->setSelectionMode(QAbstractItemView::SingleSelection);
    handMatrix->setFocusPolicy(Qt::StrongFocus);
    handMatrix->setMouseTracking(true);
    handMatrix->viewport()->setMouseTracking(true);
    handMatrix->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    handMatrix->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    QStringList ranks = {"A", "K", "Q", "J", "T", "9", "8", "7", "6", "5", "4", "3", "2"};
    for (int row = 0; row < 13; ++row) {
        for (int col = 0; col < 13; ++col) {
            QString hand;
            if (row == col) hand = ranks[row] + ranks[col];
            else if (row < col) hand = ranks[row] + ranks[col] + "s";
            else hand = ranks[col] + ranks[row] + "o";

            QTableWidgetItem *item = new QTableWidgetItem(hand);
            item->setTextAlignment(Qt::AlignCenter);
            item->setData(kInRangeRole, false);
            item->setData(kHasStrategyRole, false);
            handMatrix->setItem(row, col, item);
        }
    }

    matrixDelegate = new StrategyItemDelegate(this);
    handMatrix->setItemDelegate(matrixDelegate);
    handMatrix->installEventFilter(this);
    handMatrix->viewport()->installEventFilter(this);
    connect(handMatrix, &QTableWidget::cellClicked, this, &StrategyExplorer::onHandCellClicked);
    connect(handMatrix, &QTableWidget::currentCellChanged, this, &StrategyExplorer::onCurrentMatrixCellChanged);

    matrixFrameLayout->addWidget(handMatrix, 1);
    centerSplitter->addWidget(matrixFrame);

    // Combo Breakdown Inspector Container
    QFrame *inspectorFrame = new QFrame;
    inspectorFrame->setObjectName("cardPanel");
    QVBoxLayout *inspectorLayout = new QVBoxLayout(inspectorFrame);
    inspectorLayout->setContentsMargins(12, 10, 12, 10);
    inspectorLayout->setSpacing(8);

    QHBoxLayout *inspectorHeader = new QHBoxLayout;
    inspectorHeader->setSpacing(8);

    selectedHandLabel = new QLabel("COMBO BREAKDOWN");
    selectedHandLabel->setObjectName("sectionTitle");
    inspectorHeader->addWidget(selectedHandLabel, 1);

    btnUnpinHand = new QPushButton("Unpin");
    btnUnpinHand->setProperty("variant", "subtle");
    btnUnpinHand->setProperty("compact", true);
    btnUnpinHand->setVisible(false);
    connect(btnUnpinHand, &QPushButton::clicked, this, [this]() {
        pinned_hand_row_ = -1;
        pinned_hand_col_ = -1;
        btnUnpinHand->setVisible(false);
        if (displayed_hand_row_ >= 0 && displayed_hand_col_ >= 0) {
            inspectHandCell(displayed_hand_row_, displayed_hand_col_, false);
        }
    });
    inspectorHeader->addWidget(btnUnpinHand);

    hideBlockedCheck = new QCheckBox("Hide Blocked");
    hideBlockedCheck->setStyleSheet("font-size: 11px;");
    connect(hideBlockedCheck, &QCheckBox::toggled, this, [this](bool) {
        if (displayed_hand_row_ >= 0 && displayed_hand_col_ >= 0) {
            inspectHandCell(displayed_hand_row_, displayed_hand_col_, pinned_hand_row_ >= 0);
        }
    });
    inspectorHeader->addWidget(hideBlockedCheck);

    comboSortBox = new QComboBox;
    comboSortBox->addItems({"Suit Order", "Highest EV", "Dominant Action"});
    comboSortBox->setStyleSheet("font-size: 11px; padding: 3px 8px;");
    connect(comboSortBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (displayed_hand_row_ >= 0 && displayed_hand_col_ >= 0) {
            inspectHandCell(displayed_hand_row_, displayed_hand_col_, pinned_hand_row_ >= 0);
        }
    });
    inspectorHeader->addWidget(comboSortBox);

    inspectorLayout->addLayout(inspectorHeader);

    comboScrollArea = new QScrollArea;
    comboScrollArea->setWidgetResizable(true);
    comboScrollArea->viewport()->installEventFilter(this);

    QWidget *scrollContent = new QWidget;
    scrollContent->setStyleSheet("background-color: transparent;");
    handStrategyLayout = new QGridLayout(scrollContent);
    handStrategyLayout->setSpacing(8);
    handStrategyLayout->setContentsMargins(0, 0, 0, 0);
    handStrategyLayout->setAlignment(Qt::AlignTop);

    comboScrollArea->setWidget(scrollContent);
    inspectorLayout->addWidget(comboScrollArea, 1);

    centerSplitter->addWidget(inspectorFrame);
    centerSplitter->setStretchFactor(0, 3);
    centerSplitter->setStretchFactor(1, 2);

    rightLayout->addWidget(centerSplitter, 1);
    mainLayout->addWidget(rightWidget, 1);

    setLayout(mainLayout);
    onViewModeChanged(ViewMode::kStrategy);
}

void StrategyExplorer::updateMatrixCellSizes() {
    if (!handMatrix || !handMatrix->viewport()) return;
    int availW = handMatrix->viewport()->width();
    int availH = handMatrix->viewport()->height();
    int avail = (availH > 40) ? std::min(availW, availH) : availW;
    int cellSize = std::max(22, avail / 13);
    for (int i = 0; i < 13; ++i) {
        handMatrix->setColumnWidth(i, cellSize);
        handMatrix->setRowHeight(i, cellSize);
    }
}

bool StrategyExplorer::eventFilter(QObject *obj, QEvent *event) {
    if (obj == handMatrix || obj == handMatrix->viewport()) {
        if (event->type() == QEvent::Resize) {
            updateMatrixCellSizes();
        } else if (obj == handMatrix->viewport() && event->type() == QEvent::MouseMove) {
            auto *mouseEvt = static_cast<QMouseEvent*>(event);
            QModelIndex idx = handMatrix->indexAt(mouseEvt->pos());
            if (idx.isValid() && pinned_hand_row_ < 0) {
                int r = idx.row();
                int c = idx.column();
                if (r != displayed_hand_row_ || c != displayed_hand_col_) {
                    QTableWidgetItem *cell = handMatrix->item(r, c);
                    if (cell && cell->data(kInRangeRole).toBool()) {
                        inspectHandCell(r, c, false);
                    }
                }
            }
        }
    } else if (comboScrollArea && obj == comboScrollArea->viewport() && event->type() == QEvent::Resize) {
        refreshComboInspectorLayout();
    }
    return QDialog::eventFilter(obj, event);
}

void StrategyExplorer::onViewModeChanged(ViewMode mode) {
    current_view_mode_ = mode;
    matrixDelegate->setViewMode(mode);

    setDynamicProperty(btnStrategy, "active", mode == ViewMode::kStrategy);
    setDynamicProperty(btnEvStrategy, "active", mode == ViewMode::kStrategyAndEv);
    setDynamicProperty(btnEv, "active", mode == ViewMode::kEv);

    if (evLegendFrame) {
        evLegendFrame->setVisible(mode == ViewMode::kEv || mode == ViewMode::kStrategyAndEv);
    }

    handMatrix->viewport()->update();
}

void StrategyExplorer::onPlayerRangeToggled(int player) {
    current_display_player_ = player;
    filtered_action_index_ = -1;
    matrixDelegate->setFilteredActionIndex(-1);

    if (current_node_) {
        int acting_player = current_node_->contains("player") ? (*current_node_)["player"].get<int>() : 0;
        updateControlButtonStates(acting_player);
        updateStrategyGrid(*current_node_);
    }

    int targetRow = (pinned_hand_row_ >= 0) ? pinned_hand_row_ : displayed_hand_row_;
    int targetCol = (pinned_hand_col_ >= 0) ? pinned_hand_col_ : displayed_hand_col_;
    if (targetRow >= 0 && targetCol >= 0) {
        inspectHandCell(targetRow, targetCol, pinned_hand_row_ >= 0);
    }
}

void StrategyExplorer::onActionFilterToggled(int actionIndex) {
    if (filtered_action_index_ == actionIndex) {
        filtered_action_index_ = -1;
    } else {
        filtered_action_index_ = actionIndex;
    }
    matrixDelegate->setFilteredActionIndex(filtered_action_index_);
    if (current_node_) {
        updateStrategyGrid(*current_node_);
    }
}

void StrategyExplorer::onNavigateToActionChild(int actionIndex) {
    if (!current_tree_item_) return;
    if (current_tree_item_->childCount() == 1 &&
        current_tree_item_->child(0)->data(0, Qt::UserRole).toString() == "__DUMMY__") {
        onItemExpanded(current_tree_item_);
    }
    if (actionIndex >= 0 && actionIndex < current_tree_item_->childCount()) {
        QTreeWidgetItem* childItem = current_tree_item_->child(actionIndex);
        if (childItem && childItem->data(0, Qt::UserRole).toString() != "__DUMMY__") {
            gameTreeWidget->setCurrentItem(childItem);
            current_tree_item_->setExpanded(true);
        }
    }
}

void StrategyExplorer::buildGameTreeUI(const nlohmann::json& node,
                                       QTreeWidgetItem* parent_item,
                                       const std::string& current_path,
                                       const QString& action_label,
                                       int actor_player) {
    if (node.is_null()) return;

    QTreeWidgetItem* item = new QTreeWidgetItem;
    QString label;

    if (node.contains("node_type")) {
        std::string type = node["node_type"].get<std::string>();
        if (type == "Action") {
            int to_act_player = node.contains("player") ? node["player"].get<int>() : 0;
            QString toActTag = (to_act_player == 0 ? "[IP]" : "[OOP]");

            QString effective_action = action_label;
            if (effective_action.isEmpty() && node.contains("action_label")) {
                effective_action = QString::fromStdString(node["action_label"].get<std::string>());
            }

            if (!effective_action.isEmpty()) {
                if (effective_action.startsWith("deal:")) {
                    QString cardStr = effective_action.mid(5);
                    QString formattedCard = formatCardPlain(cardStr);
                    QString street = "Turn";
                    if (node.contains("board") && node["board"].is_array() && node["board"].size() == 5) {
                        street = "River";
                    }
                    label = QString("%1: %2 %3").arg(street, formattedCard, toActTag);
                } else {
                    int acting_who = (actor_player >= 0) ? actor_player : (1 - to_act_player);
                    QString actingTag = (acting_who == 0 ? "IP" : "OOP");
                    label = QString("%1 %2").arg(actingTag, effective_action);
                }
            } else {
                label = QString("%1 Root Decision").arg(toActTag);
            }
        } else if (type == "Chance") {
            QString street = "Turn";
            if (node.contains("board") && node["board"].is_array() && node["board"].size() == 4) {
                street = "River";
            }
            label = QString("Chance (Deal %1)").arg(street);
        } else if (type == "Terminal") {
            int acting_who = (actor_player >= 0) ? actor_player : 0;
            QString actingTag = (acting_who == 0 ? "IP" : "OOP");
            label = action_label.isEmpty() ? QString("%1 Fold").arg(actingTag) : QString("%1 %2 (Fold)").arg(actingTag, action_label);
        } else if (type == "Showdown") {
            int acting_who = (actor_player >= 0) ? actor_player : 0;
            QString actingTag = (acting_who == 0 ? "IP" : "OOP");
            label = action_label.isEmpty() ? QString("%1 Call (Showdown)").arg(actingTag) : QString("%1 %2 (Showdown)").arg(actingTag, action_label);
        }
    }

    if (label.isEmpty()) {
        label = "Node";
    }

    QString qPath = QString::fromStdString(current_path);
    item->setText(0, label);
    item->setData(0, Qt::UserRole, qPath);
    item->setData(0, Qt::UserRole + 10, action_label);
    item->setData(0, Qt::UserRole + 11, actor_player);
    path_to_item_[qPath] = item;

    if (parent_item) {
        parent_item->addChild(item);
    } else {
        gameTreeWidget->addTopLevelItem(item);
    }

    bool has_children = (node.contains("children") && node["children"].is_array() && !node["children"].empty()) ||
                        (node.contains("child") && !node["child"].is_null());
    if (!has_children) return;

    if (parent_item == nullptr) {
        populateImmediateChildren(item, node, current_path);
        item->setExpanded(true);
    } else {
        QTreeWidgetItem* dummy = new QTreeWidgetItem;
        dummy->setText(0, "Loading...");
        dummy->setData(0, Qt::UserRole, "__DUMMY__");
        item->addChild(dummy);
    }
}

void StrategyExplorer::populateImmediateChildren(QTreeWidgetItem* parent_item,
                                                 const nlohmann::json& node,
                                                 const std::string& current_path) {
    int parent_player = node.contains("player") ? node["player"].get<int>() : -1;
    if (node.contains("children") && node["children"].is_array()) {
        const auto& children = node["children"];
        for (size_t i = 0; i < children.size(); ++i) {
            const auto& child = children[i];
            if (child.contains("node") && !child["node"].is_null()) {
                std::string child_path = current_path + "/children/" + std::to_string(i) + "/node";
                QString act = "";
                if (child.contains("action")) {
                    act = QString::fromStdString(child["action"].get<std::string>());
                }
                buildGameTreeUI(child["node"], parent_item, child_path, act, parent_player);
            }
        }
    } else if (node.contains("child") && !node["child"].is_null()) {
        std::string child_path = current_path + "/child";
        buildGameTreeUI(node["child"], parent_item, child_path, "", parent_player);
    }
}

const nlohmann::json* StrategyExplorer::resolveNodeByPath(const QString& path) const {
    if (!strategy_data_ || strategy_data_->is_null()) return nullptr;
    if (path.isEmpty()) return strategy_data_.get();
    return &strategy_data_->at(nlohmann::json::json_pointer(path.toStdString()));
}

void StrategyExplorer::onItemExpanded(QTreeWidgetItem *item) {
    if (!item) return;
    if (item->childCount() == 1 && item->child(0)->data(0, Qt::UserRole).toString() == "__DUMMY__") {
        delete item->takeChild(0);

        QString path = item->data(0, Qt::UserRole).toString();
        try {
            const nlohmann::json* node_ptr = resolveNodeByPath(path);
            if (node_ptr) {
                populateImmediateChildren(item, *node_ptr, path.toStdString());
            }
        } catch (const std::exception& e) {
            qDebug() << "Error expanding node:" << e.what();
        }
    }
}

void StrategyExplorer::updateControlButtonStates(int acting_player) {
    int active_perspective = (current_display_player_ >= 0) ? current_display_player_ : acting_player;
    setDynamicProperty(btnPlayerOOP, "active", active_perspective == 1);
    setDynamicProperty(btnPlayerIP, "active", active_perspective == 0);
}

void StrategyExplorer::updateHeader(const nlohmann::json& node, const QString& last_action, int last_actor) {
    std::vector<std::string> board_cards;
    if (node.contains("board") && node["board"].is_array() && !node["board"].empty()) {
        for (const auto& c : node["board"]) {
            board_cards.push_back(c.get<std::string>());
        }
    } else if (!initial_board_.empty()) {
        board_cards = initial_board_;
    }

    QString boardHtml;
    if (!board_cards.empty()) {
        for (const auto& c : board_cards) {
            boardHtml += formatCardHtml(QString::fromStdString(c)) + " ";
        }
    } else {
        boardHtml = "<span style=\"color: #6B7280;\">Preflop (No Board)</span>";
    }
    boardCardsLabel->setText(boardHtml);

    std::string type = node.value("node_type", "Action");
    if (type == "Chance") {
        nodeInfoLabel->setText("State: <b style=\"color: #F59E0B;\">Chance Node</b> | Select a dealt card");
        potLabel->setText("Dealing next street card...");
    } else if (type == "Showdown") {
        nodeInfoLabel->setText("State: <b style=\"color: #10B981;\">Showdown</b> | Hands contested");
        double pot = node.value("pot", 0.0);
        potLabel->setText(QString("Final Pot: <b style=\"color: #34D399;\">%1 chips</b>").arg(pot, 0, 'f', 1));
    } else if (type == "Terminal") {
        nodeInfoLabel->setText("State: <b style=\"color: #EF4444;\">Folded (Terminal)</b> | Hand ended");
        double pot = node.value("pot", 0.0);
        potLabel->setText(QString("Final Pot: <b style=\"color: #34D399;\">%1 chips</b>").arg(pot, 0, 'f', 1));
    } else {
        int acting_player = node.contains("player") ? node["player"].get<int>() : 0;
        QString playerTag = (acting_player == 0 ? "IP (Player 0)" : "OOP (Player 1)");
        QString actionDesc = "Root Opening Decision";
        if (!last_action.isEmpty()) {
            if (last_action.startsWith("deal:")) {
                actionDesc = QString("Dealt %1").arg(formatCardPlain(last_action.mid(5)));
            } else {
                QString actorTag = (last_actor == 0 ? "IP" : (last_actor == 1 ? "OOP" : ""));
                actionDesc = QString("Facing: %1 %2").arg(actorTag, last_action).trimmed();
            }
        }
        nodeInfoLabel->setText(QString("To Act: <b style=\"color: #60A5FA;\">%1</b> | %2").arg(playerTag, actionDesc));

        double pot = node.contains("pot") ? node["pot"].get<double>() : 0.0;
        potLabel->setText(QString("Current Pot: <b style=\"color: #34D399;\">%1 chips</b>").arg(pot, 0, 'f', 1));
    }

    int acting_player = node.contains("player") ? node["player"].get<int>() : 0;
    updateControlButtonStates(acting_player);
}

void StrategyExplorer::updateBreadcrumbs(QTreeWidgetItem* item) {
    clearLayout(breadcrumbLayout);
    if (!item) return;

    std::vector<QTreeWidgetItem*> chain;
    for (QTreeWidgetItem* p = item; p != nullptr; p = p->parent()) {
        chain.push_back(p);
    }
    std::reverse(chain.begin(), chain.end());

    for (size_t i = 0; i < chain.size(); ++i) {
        QTreeWidgetItem* nodeItem = chain[i];
        if (i > 0) {
            QLabel *sep = new QLabel("›");
            sep->setStyleSheet("color: #6B7280; font-weight: bold;");
            breadcrumbLayout->addWidget(sep);
        }
        QPushButton *crumbBtn = new QPushButton(nodeItem->text(0));
        crumbBtn->setProperty("variant", "ghost");
        crumbBtn->setProperty("compact", true);
        if (i + 1 == chain.size()) {
            crumbBtn->setProperty("active", true);
        }
        connect(crumbBtn, &QPushButton::clicked, this, [this, nodeItem]() {
            gameTreeWidget->setCurrentItem(nodeItem);
        });
        breadcrumbLayout->addWidget(crumbBtn);
    }
}

void StrategyExplorer::updateRunoutStrip(QTreeWidgetItem* item) {
    clearLayout(runoutCardsLayout);
    if (!item || !current_node_) {
        runoutFrame->setVisible(false);
        return;
    }

    QTreeWidgetItem* chanceItem = nullptr;
    std::string curType = current_node_->value("node_type", "");
    if (curType == "Chance") {
        chanceItem = item;
    } else if (item->parent()) {
        QString parentPath = item->parent()->data(0, Qt::UserRole).toString();
        try {
            const nlohmann::json* pNode = resolveNodeByPath(parentPath);
            if (pNode && pNode->value("node_type", "") == "Chance") {
                chanceItem = item->parent();
            }
        } catch (const std::exception&) {}
    }

    if (!chanceItem) {
        runoutFrame->setVisible(false);
        return;
    }

    if (chanceItem->childCount() == 1 &&
        chanceItem->child(0)->data(0, Qt::UserRole).toString() == "__DUMMY__") {
        onItemExpanded(chanceItem);
    }

    int added = 0;
    for (int i = 0; i < chanceItem->childCount(); ++i) {
        QTreeWidgetItem* childItem = chanceItem->child(i);
        if (!childItem) continue;
        QString act = childItem->data(0, Qt::UserRole + 10).toString();
        if (!act.startsWith("deal:")) continue;
        QString cardStr = act.mid(5).trimmed();
        if (cardStr.length() < 2) continue;

        QString suitChar = cardStr.right(1).toLower();
        QPushButton *cardBtn = new QPushButton(formatCardPlain(cardStr));
        cardBtn->setFixedSize(40, 28);
        cardBtn->setProperty("cardButton", true);
        cardBtn->setProperty("cardSuit", suitChar);
        cardBtn->setProperty("cardSelected", childItem == item);
        cardBtn->setCursor(Qt::PointingHandCursor);

        connect(cardBtn, &QPushButton::clicked, this, [this, childItem, chanceItem]() {
            chanceItem->setExpanded(true);
            gameTreeWidget->setCurrentItem(childItem);
        });
        runoutCardsLayout->addWidget(cardBtn);
        added++;
    }
    runoutCardsLayout->addStretch();
    runoutFrame->setVisible(added > 0);
}

void StrategyExplorer::onCurrentTreeItemChanged(QTreeWidgetItem *current, QTreeWidgetItem *) {
    if (!current) return;
    if (current->data(0, Qt::UserRole).toString() == "__DUMMY__") return;
    onNodeSelected(current, 0);
}

void StrategyExplorer::onNodeSelected(QTreeWidgetItem *item, int) {
    if (!item) return;
    QString path = item->data(0, Qt::UserRole).toString();
    if (path == "__DUMMY__") return;

    QString last_action = item->data(0, Qt::UserRole + 10).toString();
    int last_actor = item->data(0, Qt::UserRole + 11).isValid() ? item->data(0, Qt::UserRole + 11).toInt() : -1;
    try {
        const nlohmann::json* node_ptr = resolveNodeByPath(path);
        if (!node_ptr) return;

        current_tree_item_ = item;
        current_node_ = node_ptr;
        current_display_player_ = -1;
        filtered_action_index_ = -1;
        matrixDelegate->setFilteredActionIndex(-1);

        updateHeader(*node_ptr, last_action, last_actor);
        updateBreadcrumbs(item);
        updateRunoutStrip(item);
        updateStrategyGrid(*node_ptr);

        int targetRow = pinned_hand_row_;
        int targetCol = pinned_hand_col_;
        bool current_is_in_range = false;

        if (targetRow >= 0 && targetCol >= 0) {
            QTableWidgetItem *curCell = handMatrix->item(targetRow, targetCol);
            if (curCell && curCell->data(kInRangeRole).toBool()) {
                current_is_in_range = true;
            }
        }

        if (!current_is_in_range) {
            pinned_hand_row_ = -1;
            pinned_hand_col_ = -1;
            btnUnpinHand->setVisible(false);
            for (int r = 0; r < 13 && !current_is_in_range; ++r) {
                for (int c = 0; c < 13; ++c) {
                    QTableWidgetItem *cell = handMatrix->item(r, c);
                    if (cell && cell->data(kInRangeRole).toBool()) {
                        targetRow = r;
                        targetCol = c;
                        handMatrix->setCurrentCell(r, c);
                        current_is_in_range = true;
                        break;
                    }
                }
            }
        }

        if (current_is_in_range && targetRow >= 0 && targetCol >= 0) {
            inspectHandCell(targetRow, targetCol, pinned_hand_row_ >= 0);
        } else {
            clearLayout(handStrategyLayout);
            current_combo_cards_.clear();
            selectedHandLabel->setText("COMBO BREAKDOWN (No live combos at node)");
        }
    } catch (const std::exception& e) {
        qDebug() << "Error retrieving node at path" << path << ":" << e.what();
    }
}

void StrategyExplorer::updateStrategyGrid(const nlohmann::json& node) {
    current_node_ = &node;
    clearLayout(roughStrategyLayout);
    clearLayout(stackedBarHost->layout());

    // Board cards for blocker exclusion
    std::vector<std::string> board_cards;
    if (node.contains("board") && node["board"].is_array() && !node["board"].empty()) {
        for (const auto& c : node["board"]) {
            board_cards.push_back(c.get<std::string>());
        }
    } else if (!initial_board_.empty()) {
        board_cards = initial_board_;
    }

    bool has_strategy = node.contains("strategy") && !node["strategy"].is_null() &&
                        node["strategy"].is_object() &&
                        node["strategy"].contains("strategy") &&
                        node["strategy"]["strategy"].is_array();

    int acting_player = node.contains("player") ? node["player"].get<int>() : 0;
    int display_player = (current_display_player_ >= 0) ? current_display_player_ : acting_player;
    bool is_acting_perspective = has_strategy && (display_player == acting_player);

    if (!strategy_data_ || !strategy_data_->contains("ranges") ||
        !(*strategy_data_)["ranges"].is_array() ||
        display_player >= static_cast<int>((*strategy_data_)["ranges"].size())) {
        for (int r = 0; r < 13; ++r) {
            for (int c = 0; c < 13; ++c) {
                if (QTableWidgetItem *item = handMatrix->item(r, c)) {
                    item->setData(kInRangeRole, false);
                    item->setData(kHasStrategyRole, false);
                    item->setToolTip("");
                }
            }
        }
        handMatrix->viewport()->update();
        return;
    }

    const auto& player_range = (*strategy_data_)["ranges"][display_player];
    const nlohmann::json empty_json;
    const nlohmann::json& strat_matrix = has_strategy ? node["strategy"]["strategy"] : empty_json;
    bool has_evs = has_strategy && node["strategy"].contains("evs") && node["strategy"]["evs"].is_array();
    const nlohmann::json& ev_matrix = has_evs ? node["strategy"]["evs"] : empty_json;

    QStringList action_names;
    QList<QColor> action_colors;
    if (is_acting_perspective) {
        extractActionInfo(node, strat_matrix, action_names, action_colors);
    }

    struct HandData {
        double total_ev = 0.0;
        int ev_count = 0;
        int count = 0;
        std::vector<double> action_freqs;
    };
    std::map<QString, HandData> category_data;
    std::vector<double> total_action_freqs(action_names.size(), 0.0);
    double total_live_combos = 0.0;

    for (size_t h = 0; h < player_range.size(); ++h) {
        QString hand_str = QString::fromStdString(player_range[h].get<std::string>());
        if (hand_str.length() < 4) continue;

        QString c1 = hand_str.mid(0, 2);
        QString c2 = hand_str.mid(2, 2);
        if (isComboBlockedByBoard(c1, c2, board_cards)) {
            continue; // Exclude dead combos from matrix averages, EVs, and summary counts
        }

        QString category = canonicalHandCategory(hand_str);
        if (category.isEmpty()) continue;

        HandData& cd = category_data[category];
        cd.count++;
        total_live_combos += 1.0;

        if (!is_acting_perspective) continue;
        if (h >= strat_matrix.size()) continue;

        const auto& hand_strats = strat_matrix[h];
        if (cd.action_freqs.empty()) {
            cd.action_freqs.resize(hand_strats.size(), 0.0);
        }
        for (size_t a = 0; a < hand_strats.size(); ++a) {
            double f = hand_strats[a].get<double>();
            cd.action_freqs[a] += f;
            if (a < total_action_freqs.size()) {
                total_action_freqs[a] += f;
            }
        }

        if (has_evs && h < ev_matrix.size() && ev_matrix[h].is_array() && !ev_matrix[h].empty()) {
            double weighted_ev = 0.0;
            double prob_sum = 0.0;
            bool any_valid = false;
            for (size_t a = 0; a < hand_strats.size() && a < ev_matrix[h].size(); ++a) {
                if (ev_matrix[h][a].is_null()) continue;
                double p = hand_strats[a].get<double>();
                double ev_val = ev_matrix[h][a].get<double>();
                weighted_ev += p * ev_val;
                prob_sum += p;
                any_valid = true;
            }
            if (any_valid) {
                if (prob_sum > 1e-6 && std::abs(prob_sum - 1.0) > 1e-3) {
                    weighted_ev /= prob_sum;
                }
                cd.total_ev += weighted_ev;
                cd.ev_count++;
            }
        }
    }

    double min_ev = 1e9;
    double max_ev = -1e9;
    if (is_acting_perspective) {
        for (const auto& pair : category_data) {
            if (pair.second.ev_count > 0) {
                double avg_ev = pair.second.total_ev / pair.second.ev_count;
                min_ev = std::min(min_ev, avg_ev);
                max_ev = std::max(max_ev, avg_ev);
            }
        }
    }
    if (min_ev > max_ev) {
        min_ev = 0.0;
        max_ev = 0.0;
    }
    evMinLabel->setText(QString::number(min_ev, 'f', 1));
    evMaxLabel->setText((max_ev >= 0 ? "+" : "") + QString::number(max_ev, 'f', 1));

    const QString ranks = "AKQJT98765432";
    for (int row = 0; row < 13; ++row) {
        for (int col = 0; col < 13; ++col) {
            QString category;
            if (row == col) category = QString(ranks[row]) + ranks[col];
            else if (row < col) category = QString(ranks[row]) + ranks[col] + "s";
            else category = QString(ranks[col]) + ranks[row] + "o";

            QTableWidgetItem *item = handMatrix->item(row, col);
            if (!item) continue;
            item->setText(category);

            if (category_data.count(category)) {
                const HandData& cd = category_data[category];
                item->setData(kInRangeRole, true);

                if (is_acting_perspective) {
                    QList<QVariant> freqs;
                    for (double f : cd.action_freqs) {
                        freqs.append(f / cd.count);
                    }
                    QList<QVariant> colorsList;
                    for (const auto& c : action_colors) colorsList.append(c);

                    bool cell_has_ev = (cd.ev_count > 0);
                    double avg_ev = cell_has_ev ? (cd.total_ev / cd.ev_count) : 0.0;
                    QColor evColor = cell_has_ev ? computeEvColor(avg_ev, min_ev, max_ev) : QColor("#334155");

                    item->setData(kFreqsRole, freqs);
                    item->setData(kColorsRole, colorsList);
                    item->setData(kEvRole, avg_ev);
                    item->setData(kEvColorRole, evColor);
                    item->setData(kHasStrategyRole, true);
                    item->setData(kHasEvRole, cell_has_ev);

                    QStringList tipLines;
                    tipLines << QString("%1 (%2 live combos)").arg(category).arg(cd.count);
                    if (cell_has_ev) {
                        tipLines << QString("Weighted EV: %1%2").arg(avg_ev >= 0 ? "+" : "", QString::number(avg_ev, 'f', 2));
                    }
                    for (int a = 0; a < freqs.size() && a < action_names.size(); ++a) {
                        tipLines << QString("%1: %2%").arg(action_names[a]).arg(freqs[a].toDouble() * 100.0, 0, 'f', 1);
                    }
                    item->setToolTip(tipLines.join("\n"));
                } else {
                    item->setData(kFreqsRole, QVariant());
                    item->setData(kColorsRole, QVariant());
                    item->setData(kEvRole, 0.0);
                    item->setData(kEvColorRole, QColor("#1E3A5F"));
                    item->setData(kHasStrategyRole, false);
                    item->setData(kHasEvRole, false);
                    item->setToolTip(QString("%1 (%2 live combos in %3 range)")
                                         .arg(category)
                                         .arg(cd.count)
                                         .arg(display_player == 0 ? "IP" : "OOP"));
                }
            } else {
                item->setData(kFreqsRole, QVariant());
                item->setData(kColorsRole, QVariant());
                item->setData(kEvRole, 0.0);
                item->setData(kEvColorRole, QColor("#161E2E"));
                item->setData(kInRangeRole, false);
                item->setData(kHasStrategyRole, false);
                item->setData(kHasEvRole, false);
                item->setToolTip(QString("%1 (Out of range / all combos blocked)").arg(category));
            }
        }
    }

    // Populate Range Action Summary
    if (is_acting_perspective && total_live_combos > 0 && !action_names.isEmpty()) {
        stackedBarHost->setVisible(true);
        QList<double> barFreqs;
        for (double f : total_action_freqs) barFreqs.append(f);
        stackedBarHost->layout()->addWidget(new StackedActionBar(barFreqs, action_colors, action_names));

        bool has_action_children = node.contains("children") && node["children"].is_array() &&
                                   static_cast<int>(node["children"].size()) == action_names.size();

        for (int a = 0; a < action_names.size(); ++a) {
            double pct = (total_action_freqs[a] / total_live_combos) * 100.0;
            double combos = total_action_freqs[a];

            QFrame *cell = new QFrame;
            QColor color = action_colors[a];
            bool isFiltered = (filtered_action_index_ == a);
            QString borderCss = isFiltered
                ? "2px solid #F59E0B"
                : "1px solid rgba(255,255,255,0.18)";
            cell->setStyleSheet(QString(
                "QFrame { background-color: %1; border-radius: 6px; border: %2; }")
                .arg(color.name(), borderCss));

            QVBoxLayout *cellLayout = new QVBoxLayout(cell);
            cellLayout->setContentsMargins(8, 6, 8, 6);
            cellLayout->setSpacing(2);

            QHBoxLayout *topRow = new QHBoxLayout;
            topRow->setSpacing(4);

            QPushButton *filterBtn = new QPushButton(action_names[a]);
            filterBtn->setStyleSheet(
                "QPushButton { background: transparent; border: none; color: #FFFFFF; "
                "font-weight: 700; font-size: 11px; padding: 0; text-align: left; }"
                "QPushButton:hover { text-decoration: underline; }");
            filterBtn->setCursor(Qt::PointingHandCursor);
            filterBtn->setToolTip("Click to highlight this action in the 13×13 matrix");
            connect(filterBtn, &QPushButton::clicked, this, [this, a]() {
                onActionFilterToggled(a);
            });
            topRow->addWidget(filterBtn, 1);

            if (has_action_children) {
                QPushButton *drillBtn = new QPushButton("→");
                drillBtn->setFixedSize(20, 18);
                drillBtn->setStyleSheet(
                    "QPushButton { background-color: rgba(17,24,39,0.45); border: 1px solid rgba(255,255,255,0.25); "
                    "color: #FFFFFF; border-radius: 4px; font-size: 11px; padding: 0; }"
                    "QPushButton:hover { background-color: rgba(17,24,39,0.8); }");
                drillBtn->setCursor(Qt::PointingHandCursor);
                drillBtn->setToolTip(QString("Step into %1").arg(action_names[a]));
                connect(drillBtn, &QPushButton::clicked, this, [this, a]() {
                    onNavigateToActionChild(a);
                });
                topRow->addWidget(drillBtn);
            }
            cellLayout->addLayout(topRow);

            QLabel *pctLabel = new QLabel(QString("%1%").arg(pct, 0, 'f', 1));
            pctLabel->setStyleSheet("font-size: 15px; font-weight: 700; color: #FFFFFF;");
            cellLayout->addWidget(pctLabel);

            QLabel *combosLabel = new QLabel(QString("%1 / %2 combos")
                .arg(combos, 0, 'f', 1)
                .arg(static_cast<int>(total_live_combos)));
            combosLabel->setStyleSheet("font-size: 10px; color: rgba(255,255,255,0.88);");
            cellLayout->addWidget(combosLabel);

            roughStrategyLayout->addWidget(cell, 0, a);
        }
    } else {
        stackedBarHost->setVisible(false);
        QFrame *banner = new QFrame;
        banner->setObjectName("statusBanner");
        QHBoxLayout *bannerLayout = new QHBoxLayout(banner);
        bannerLayout->setContentsMargins(10, 8, 10, 8);

        QString playerText = (display_player == 0 ? "IP (P0)" : "OOP (P1)");
        QString msg = has_strategy
            ? QString("Viewing Opponent Range (%1, not acting at this node) — %2 live combos")
                  .arg(playerText).arg(static_cast<int>(total_live_combos))
            : QString("No decision strategy at this node — showing live combos for %1 (%2 combos)")
                  .arg(playerText).arg(static_cast<int>(total_live_combos));
        QLabel *msgLabel = new QLabel(msg);
        msgLabel->setStyleSheet("color: #93C5FD; font-size: 12px; font-weight: 600;");
        bannerLayout->addWidget(msgLabel, 1);

        if (has_strategy && display_player != acting_player) {
            QPushButton *switchBack = new QPushButton(
                QString("Back to %1").arg(acting_player == 0 ? "IP (P0)" : "OOP (P1)"));
            switchBack->setProperty("variant", "primary");
            switchBack->setProperty("compact", true);
            connect(switchBack, &QPushButton::clicked, this, [this]() {
                onPlayerRangeToggled(-1);
            });
            bannerLayout->addWidget(switchBack);
        }
        roughStrategyLayout->addWidget(banner, 0, 0);
    }

    handMatrix->viewport()->update();
}

void StrategyExplorer::onHandCellClicked(int row, int col) {
    if (pinned_hand_row_ == row && pinned_hand_col_ == col) {
        // Clicking the same pinned cell unpins back to hover-preview mode
        pinned_hand_row_ = -1;
        pinned_hand_col_ = -1;
        btnUnpinHand->setVisible(false);
        inspectHandCell(row, col, false);
    } else {
        pinned_hand_row_ = row;
        pinned_hand_col_ = col;
        btnUnpinHand->setVisible(true);
        inspectHandCell(row, col, true);
    }
}

void StrategyExplorer::onCurrentMatrixCellChanged(int currentRow, int currentColumn, int, int) {
    if (currentRow < 0 || currentColumn < 0) return;
    if (pinned_hand_row_ < 0) {
        inspectHandCell(currentRow, currentColumn, false);
    }
}

void StrategyExplorer::refreshComboInspectorLayout() {
    if (!handStrategyLayout || current_combo_cards_.empty()) return;

    QLayoutItem *item;
    while ((item = handStrategyLayout->takeAt(0)) != nullptr) {
        delete item;
    }

    int availW = comboScrollArea ? comboScrollArea->viewport()->width() : 420;
    int cols = std::clamp(availW / 225, 1, 3);
    for (int i = 0; i < static_cast<int>(current_combo_cards_.size()); ++i) {
        handStrategyLayout->addWidget(current_combo_cards_[i], i / cols, i % cols);
    }
}

void StrategyExplorer::inspectHandCell(int row, int col, bool isPinned) {
    displayed_hand_row_ = row;
    displayed_hand_col_ = col;

    QTableWidgetItem *item = handMatrix->item(row, col);
    if (!item) return;

    QString category = item->text();
    if (category.isEmpty()) return;

    QString modeTag = isPinned ? "Pinned" : "Preview";
    selectedHandLabel->setText(
        QString("COMBO BREAKDOWN — <b style=\"color: #F59E0B;\">%1</b> "
                "<span style=\"color: #6B7280; font-weight: normal;\">(%2)</span>")
            .arg(category, modeTag));

    clearLayout(handStrategyLayout);
    current_combo_cards_.clear();

    if (!current_node_ || !strategy_data_ || !strategy_data_->contains("ranges")) return;

    bool has_strategy = current_node_->contains("strategy") && !(*current_node_)["strategy"].is_null() &&
                        (*current_node_)["strategy"].is_object() &&
                        (*current_node_)["strategy"].contains("strategy") &&
                        (*current_node_)["strategy"]["strategy"].is_array();

    int acting_player = current_node_->contains("player") ? (*current_node_)["player"].get<int>() : 0;
    int display_player = (current_display_player_ >= 0) ? current_display_player_ : acting_player;
    bool is_acting_perspective = has_strategy && (display_player == acting_player);

    if (display_player >= static_cast<int>((*strategy_data_)["ranges"].size())) return;
    const auto& player_range = (*strategy_data_)["ranges"][display_player];

    std::vector<std::string> board_cards;
    if (current_node_->contains("board") && (*current_node_)["board"].is_array()) {
        for (const auto& c : (*current_node_)["board"]) board_cards.push_back(c.get<std::string>());
    } else if (!initial_board_.empty()) {
        board_cards = initial_board_;
    }

    const nlohmann::json empty_json;
    const nlohmann::json& strat_matrix = has_strategy ? (*current_node_)["strategy"]["strategy"] : empty_json;
    bool has_evs = has_strategy && (*current_node_)["strategy"].contains("evs") &&
                   (*current_node_)["strategy"]["evs"].is_array();
    const nlohmann::json& ev_matrix = has_evs ? (*current_node_)["strategy"]["evs"] : empty_json;

    QStringList action_names;
    QList<QColor> action_colors;
    if (is_acting_perspective) {
        extractActionInfo(*current_node_, strat_matrix, action_names, action_colors);
    }

    struct ComboEntry {
        QString c1;
        QString c2;
        bool isBlocked = false;
        bool hasEv = false;
        double weightedEv = 0.0;
        double dominantFreq = 0.0;
        std::vector<double> freqs;
        std::vector<bool> actionHasEv;
        std::vector<double> actionEvs;
    };
    std::vector<ComboEntry> entries;

    for (size_t h = 0; h < player_range.size(); ++h) {
        QString hand_str = QString::fromStdString(player_range[h].get<std::string>());
        if (hand_str.length() < 4) continue;
        if (canonicalHandCategory(hand_str) != category) continue;

        ComboEntry entry;
        entry.c1 = hand_str.mid(0, 2);
        entry.c2 = hand_str.mid(2, 2);
        entry.isBlocked = isComboBlockedByBoard(entry.c1, entry.c2, board_cards);

        if (hideBlockedCheck && hideBlockedCheck->isChecked() && entry.isBlocked) {
            continue;
        }

        if (is_acting_perspective && h < strat_matrix.size()) {
            const auto& hand_strats = strat_matrix[h];
            double prob_sum = 0.0;
            for (size_t a = 0; a < hand_strats.size() && a < static_cast<size_t>(action_names.size()); ++a) {
                double p = hand_strats[a].get<double>();
                entry.freqs.push_back(p);
                entry.dominantFreq = std::max(entry.dominantFreq, p);

                bool actEvOk = (has_evs && h < ev_matrix.size() && ev_matrix[h].is_array() &&
                                a < ev_matrix[h].size() && !ev_matrix[h][a].is_null());
                double actEv = actEvOk ? ev_matrix[h][a].get<double>() : 0.0;
                entry.actionHasEv.push_back(actEvOk);
                entry.actionEvs.push_back(actEv);

                if (actEvOk) {
                    entry.weightedEv += p * actEv;
                    prob_sum += p;
                    entry.hasEv = true;
                }
            }
            if (entry.hasEv && prob_sum > 1e-6 && std::abs(prob_sum - 1.0) > 1e-3) {
                entry.weightedEv /= prob_sum;
            }
        }

        entries.push_back(std::move(entry));
    }

    int sortMode = comboSortBox ? comboSortBox->currentIndex() : 0;
    if (sortMode == 1) { // Highest EV (live combos first)
        std::stable_sort(entries.begin(), entries.end(), [](const ComboEntry& a, const ComboEntry& b) {
            if (a.isBlocked != b.isBlocked) return !a.isBlocked;
            return a.weightedEv > b.weightedEv;
        });
    } else if (sortMode == 2) { // Dominant Action %
        std::stable_sort(entries.begin(), entries.end(), [](const ComboEntry& a, const ComboEntry& b) {
            if (a.isBlocked != b.isBlocked) return !a.isBlocked;
            return a.dominantFreq > b.dominantFreq;
        });
    }

    for (const ComboEntry& entry : entries) {
        QFrame *strategyBox = new QFrame;
        if (entry.isBlocked) {
            strategyBox->setStyleSheet(
                "QFrame { background-color: #161E2E; border-radius: 6px; border: 1px dashed #4B5563; }");
        } else {
            strategyBox->setStyleSheet(
                "QFrame { background-color: #111827; border-radius: 6px; border: 1px solid #374151; }");
        }

        QVBoxLayout *boxLayout = new QVBoxLayout(strategyBox);
        boxLayout->setSpacing(4);
        boxLayout->setContentsMargins(8, 7, 8, 7);

        QHBoxLayout *comboHeader = new QHBoxLayout;
        QLabel *cardsLabel = new QLabel(formatCardHtml(entry.c1) + " " + formatCardHtml(entry.c2));
        cardsLabel->setTextFormat(Qt::RichText);
        comboHeader->addWidget(cardsLabel);

        if (entry.isBlocked) {
            QLabel *blockedBadge = new QLabel("BLOCKED");
            blockedBadge->setStyleSheet(
                "color: #FCA5A5; font-size: 9px; font-weight: bold; "
                "background-color: #450A0A; padding: 2px 5px; border-radius: 3px;");
            comboHeader->addWidget(blockedBadge);
        } else if (entry.hasEv) {
            QString evColor = entry.weightedEv >= 0.0 ? "#34D399" : "#FCA5A5";
            QLabel *evBadge = new QLabel(
                QString("EV %1%2").arg(entry.weightedEv >= 0 ? "+" : "", QString::number(entry.weightedEv, 'f', 1)));
            evBadge->setStyleSheet(QString("color: %1; font-size: 10px; font-weight: 700;").arg(evColor));
            comboHeader->addWidget(evBadge);
        }
        comboHeader->addStretch();
        boxLayout->addLayout(comboHeader);

        if (entry.isBlocked) {
            QLabel *deadMsg = new QLabel("Card appears on board");
            deadMsg->setStyleSheet("color: #6B7280; font-size: 10px; font-style: italic;");
            boxLayout->addWidget(deadMsg);
        } else if (!is_acting_perspective) {
            QLabel *rangeOnlyMsg = new QLabel("In range (opponent / non-decision)");
            rangeOnlyMsg->setStyleSheet("color: #93C5FD; font-size: 10px;");
            boxLayout->addWidget(rangeOnlyMsg);
        } else {
            for (size_t a = 0; a < entry.freqs.size() && a < static_cast<size_t>(action_names.size()); ++a) {
                double pct = entry.freqs[a] * 100.0;
                QColor actColor = action_colors[static_cast<int>(a)];

                QHBoxLayout *actRow = new QHBoxLayout;
                actRow->setSpacing(6);

                QLabel *actLabel = new QLabel(action_names[static_cast<int>(a)]);
                actLabel->setMinimumWidth(52);
                actLabel->setStyleSheet(QString("color: %1; font-size: 10px; font-weight: 700;").arg(actColor.name()));
                actRow->addWidget(actLabel);

                QProgressBar *bar = new QProgressBar;
                bar->setRange(0, 1000);
                bar->setValue(static_cast<int>(std::round(pct * 10.0)));
                bar->setTextVisible(false);
                bar->setFixedHeight(6);
                bar->setStyleSheet(QString(
                    "QProgressBar { background-color: #1F2937; border: none; border-radius: 3px; min-height: 6px; }"
                    "QProgressBar::chunk { background-color: %1; border-radius: 3px; }")
                    .arg(actColor.name()));
                actRow->addWidget(bar, 1);

                QString valueText = QString("%1%").arg(pct, 4, 'f', 1);
                if (a < entry.actionHasEv.size() && entry.actionHasEv[a]) {
                    double aev = entry.actionEvs[a];
                    valueText += QString(" (%1%2)").arg(aev >= 0 ? "+" : "", QString::number(aev, 'f', 1));
                }
                QLabel *pctValue = new QLabel(valueText);
                pctValue->setStyleSheet("color: #D1D5DB; font-size: 10px; font-family: monospace;");
                actRow->addWidget(pctValue);

                boxLayout->addLayout(actRow);
            }
        }

        current_combo_cards_.push_back(strategyBox);
    }

    if (current_combo_cards_.empty()) {
        QLabel *emptyLbl = new QLabel(
            hideBlockedCheck && hideBlockedCheck->isChecked()
                ? "All combos of this hand are blocked by the board."
                : "No combos in range for this hand.");
        emptyLbl->setObjectName("mutedLabel");
        current_combo_cards_.push_back(emptyLbl);
    }

    refreshComboInspectorLayout();
}

bool StrategyExplorer::verifyChanceNodeStrategies() {
    QTreeWidgetItem* turnItem = nullptr;
    std::function<void(QTreeWidgetItem*)> findTurnNode = [&](QTreeWidgetItem* item) {
        if (!item) return;
        if (item->childCount() == 1 && item->child(0)->data(0, Qt::UserRole).toString() == "__DUMMY__") {
            onItemExpanded(item);
        }
        QString text = item->text(0);
        if (text.startsWith("Turn:") || text.startsWith("River:")) {
            if (!turnItem) turnItem = item;
            return;
        }
        for (int i = 0; i < item->childCount(); ++i) {
            findTurnNode(item->child(i));
        }
    };

    for (int i = 0; i < gameTreeWidget->topLevelItemCount(); ++i) {
        findTurnNode(gameTreeWidget->topLevelItem(i));
    }

    if (!turnItem) {
        qDebug() << "[VERIFY FAIL] Could not find any Turn or River child item after chance node in game tree";
        return false;
    }

    qDebug() << "[VERIFY] Found chance child node in tree:" << turnItem->text(0);

    gameTreeWidget->setCurrentItem(turnItem);
    onNodeSelected(turnItem, 0);

    if (!current_node_ || !current_node_->contains("strategy")) {
        qDebug() << "[VERIFY FAIL] Selected turn node does not contain strategy";
        return false;
    }

    if (boardCardsLabel->text().isEmpty()) {
        qDebug() << "[VERIFY FAIL] Board cards label is empty";
        return false;
    }

    int in_range_cells = 0;
    int cells_with_valid_strat = 0;
    int finite_ev_cells = 0;
    for (int r = 0; r < 13; ++r) {
        for (int c = 0; c < 13; ++c) {
            QTableWidgetItem *cell = handMatrix->item(r, c);
            if (!cell) continue;
            if (cell->data(kInRangeRole).toBool()) {
                in_range_cells++;
                QVariant freqsVar = cell->data(kFreqsRole);
                QVariant colorsVar = cell->data(kColorsRole);
                if (freqsVar.isValid() && colorsVar.isValid()) {
                    QList<QVariant> freqs = freqsVar.toList();
                    QList<QVariant> colors = colorsVar.toList();
                    if (!freqs.isEmpty() && freqs.size() == colors.size()) {
                        double sum = 0.0;
                        for (const auto& f : freqs) sum += f.toDouble();
                        if (sum > 0.001) {
                            cells_with_valid_strat++;
                        }
                    }
                }
                if (cell->data(kHasEvRole).toBool() && std::isfinite(cell->data(kEvRole).toDouble())) {
                    finite_ev_cells++;
                }
            }
        }
    }

    qDebug() << "[VERIFY] In-range cells on turn:" << in_range_cells
             << "| Valid strat cells:" << cells_with_valid_strat
             << "| Finite weighted EV cells:" << finite_ev_cells;

    if (in_range_cells == 0 || cells_with_valid_strat == 0 || finite_ev_cells == 0) {
        qDebug() << "[VERIFY FAIL] Invalid strategy or EV cells on turn node!";
        return false;
    }

    // Verify board-blocked combo exclusion on Turn: find a pocket pair whose rank is on the board
    if (current_node_->contains("board") && (*current_node_)["board"].is_array()) {
        const QString ranks = "AKQJT98765432";
        for (const auto& bc : (*current_node_)["board"]) {
            QString bcard = QString::fromStdString(bc.get<std::string>());
            if (bcard.length() >= 2) {
                int rIdx = ranks.indexOf(bcard.left(1).toUpper());
                if (rIdx >= 0) {
                    QTableWidgetItem* pairCell = handMatrix->item(rIdx, rIdx);
                    if (pairCell && pairCell->data(kInRangeRole).toBool()) {
                        QString tip = pairCell->toolTip();
                        if (tip.contains("6 live combos")) {
                            qDebug() << "[VERIFY FAIL] Blocked combos were NOT excluded for pair" << pairCell->text() << tip;
                            return false;
                        }
                    }
                }
            }
        }
    }

    // Verify perspective toggle to non-acting player does NOT expose mismatched strategy
    int acting = current_node_->contains("player") ? (*current_node_)["player"].get<int>() : 0;
    onPlayerRangeToggled(1 - acting);
    for (int r = 0; r < 13; ++r) {
        for (int c = 0; c < 13; ++c) {
            QTableWidgetItem *cell = handMatrix->item(r, c);
            if (cell && cell->data(kHasStrategyRole).toBool()) {
                qDebug() << "[VERIFY FAIL] Non-acting perspective should not bind acting player's strategy matrix!";
                return false;
            }
        }
    }
    onPlayerRangeToggled(acting);

    // Verify Combo Breakdown Inspector
    int test_r = -1, test_c = -1;
    for (int r = 0; r < 13 && test_r == -1; ++r) {
        for (int c = 0; c < 13; ++c) {
            QTableWidgetItem *cell = handMatrix->item(r, c);
            if (cell && cell->data(kInRangeRole).toBool()) {
                test_r = r;
                test_c = c;
                break;
            }
        }
    }
    if (test_r >= 0 && test_c >= 0) {
        onHandCellClicked(test_r, test_c);
    }

    if (handStrategyLayout->count() == 0) {
        qDebug() << "[VERIFY FAIL] Combo breakdown inspector has no boxes for in-range cell" << test_r << test_c;
        return false;
    }

    if (roughStrategyLayout->count() == 0) {
        qDebug() << "[VERIFY FAIL] Rough strategy action summary has no cards";
        return false;
    }

    qDebug() << "[VERIFY SUCCESS] Chance child node displays strategies, weighted EVs, blocked-combo exclusion, perspective safety, and combo breakdown properly!";
    return true;
}
