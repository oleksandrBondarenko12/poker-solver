#ifndef STRATEGYEXPLORER_H
#define STRATEGYEXPLORER_H

#include <QColor>
#include <QDialog>
#include <QMap>
#include <QStyledItemDelegate>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QEvent;
class QFrame;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QLayout;
class QPushButton;
class QScrollArea;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

enum class ViewMode {
    kStrategy,
    kEv,
    kStrategyAndEv
};

class StrategyItemDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit StrategyItemDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent), view_mode_(ViewMode::kStrategy) {}

    void setViewMode(ViewMode mode) { view_mode_ = mode; }
    ViewMode getViewMode() const { return view_mode_; }

    void setFilteredActionIndex(int idx) { filtered_action_index_ = idx; }
    int getFilteredActionIndex() const { return filtered_action_index_; }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

private:
    ViewMode view_mode_;
    int filtered_action_index_ = -1;
};

class StrategyExplorer : public QDialog {
    Q_OBJECT

public:
    explicit StrategyExplorer(std::shared_ptr<const nlohmann::json> strategy_data,
                              QWidget *parent = nullptr);
    explicit StrategyExplorer(const nlohmann::json& strategy_data,
                              QWidget *parent = nullptr);
    ~StrategyExplorer() override;

    static QColor getActionColor(const QString& action_name, int action_index, int total_actions);
    static QString formatCardHtml(const QString& card_str);
    static QString formatCardPlain(const QString& card_str);
    static QColor computeEvColor(double ev, double min_ev, double max_ev);

    bool verifyChanceNodeStrategies();

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private slots:
    void onNodeSelected(QTreeWidgetItem *item, int column);
    void onCurrentTreeItemChanged(QTreeWidgetItem *current, QTreeWidgetItem *previous);
    void onHandCellClicked(int row, int col);
    void onCurrentMatrixCellChanged(int currentRow, int currentColumn, int previousRow, int previousColumn);
    void onViewModeChanged(ViewMode mode);
    void onPlayerRangeToggled(int player);
    void onItemExpanded(QTreeWidgetItem *item);
    void onActionFilterToggled(int actionIndex);
    void onNavigateToActionChild(int actionIndex);

private:
    void setupUI();
    void buildGameTreeUI(const nlohmann::json& node,
                         QTreeWidgetItem* parent_item,
                         const std::string& current_path = "",
                         const QString& action_label = "",
                         int actor_player = -1);
    void populateImmediateChildren(QTreeWidgetItem* parent_item,
                                   const nlohmann::json& node,
                                   const std::string& current_path);
    const nlohmann::json* resolveNodeByPath(const QString& path) const;
    void updateHeader(const nlohmann::json& node, const QString& last_action = "", int last_actor = -1);
    void updateBreadcrumbs(QTreeWidgetItem* item);
    void updateRunoutStrip(QTreeWidgetItem* item);
    void updateControlButtonStates(int acting_player);
    void updateStrategyGrid(const nlohmann::json& strategy_node);
    void inspectHandCell(int row, int col, bool isPinned);
    void refreshComboInspectorLayout();
    void updateMatrixCellSizes();
    void clearLayout(QLayout* layout);
    void setDynamicProperty(QWidget* w, const char* name, const QVariant& value);

    // UI Elements
    QTreeWidget *gameTreeWidget;
    QTableWidget *handMatrix;
    StrategyItemDelegate *matrixDelegate;

    // Header Widgets
    QLabel *boardCardsLabel;
    QLabel *nodeInfoLabel;
    QLabel *potLabel;

    // Breadcrumb & Runout Strip
    QHBoxLayout *breadcrumbLayout;
    QFrame *runoutFrame;
    QHBoxLayout *runoutCardsLayout;

    // Control Buttons
    QPushButton *btnStrategy;
    QPushButton *btnEvStrategy;
    QPushButton *btnEv;
    QPushButton *btnPlayerIP;
    QPushButton *btnPlayerOOP;

    // EV Legend
    QFrame *evLegendFrame;
    QLabel *evMinLabel;
    QLabel *evMaxLabel;

    // Dynamic Strategy & Inspector Layouts
    QVBoxLayout *roughContainerLayout;
    QWidget *stackedBarHost;
    QGridLayout *roughStrategyLayout;

    QLabel *selectedHandLabel;
    QPushButton *btnUnpinHand;
    QCheckBox *hideBlockedCheck;
    QComboBox *comboSortBox;
    QScrollArea *comboScrollArea;
    QGridLayout *handStrategyLayout;

    // State (Zero-copy shared pointer + non-owning node pointer)
    std::shared_ptr<const nlohmann::json> strategy_data_;
    const nlohmann::json* current_node_ = nullptr;
    QTreeWidgetItem* current_tree_item_ = nullptr;

    ViewMode current_view_mode_ = ViewMode::kStrategy;
    int current_display_player_ = -1; // -1 means follow node acting player
    int filtered_action_index_ = -1;

    int pinned_hand_row_ = -1;
    int pinned_hand_col_ = -1;
    int displayed_hand_row_ = -1;
    int displayed_hand_col_ = -1;
    std::vector<QWidget*> current_combo_cards_;

    std::vector<std::string> initial_board_;
    QMap<QString, QTreeWidgetItem*> path_to_item_;
};

#endif // STRATEGYEXPLORER_H
