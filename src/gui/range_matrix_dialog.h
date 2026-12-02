#ifndef RANGESELECTOR_H
#define RANGESELECTOR_H

#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTextEdit>
#include <array>
#include <vector>

class QComboBox;

class RangeCellDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit RangeCellDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

class RangeSelector : public QDialog {
    Q_OBJECT

public:
    explicit RangeSelector(QWidget *parent = nullptr,
                           bool isIP = true,
                           std::vector<int> board_ints = {});
    QString getSelectedRange() const { return selectedRange_; }
    void setSelectedRange(const QString& range);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private slots:
    void confirmSelection();
    void clearRange();
    void exportRange();
    void importRange();
    void openRangeFolder();
    void updateRangeFromText();
    void onSliderValueChanged(int value);
    void onPresetSelected(int index);

private:
    void setupUI(bool isIP);
    void setupRangeTable();
    void updateTableCellSizes();
    void paintCell(int row, int column, double weight);
    void syncTableToText();
    void syncTextToTable();
    void updateValidationAndStats();
    QString getCellId(int row, int column) const;
    QString getRangesDirectory() const;

    QTextEdit *rangeText;
    QSlider *rangeSlider;
    QLabel *sliderValueLabel;
    QLabel *statsLabel;
    QComboBox *presetCombo;
    QPushButton *confirmButton;
    QTableWidget *rangeTable;
    RangeCellDelegate *cellDelegate;

    const QStringList ranks = {"A", "K", "Q", "J", "T", "9", "8", "7", "6", "5", "4", "3", "2"};
    std::array<std::array<double, 13>, 13> weights_{};
    QStringList extra_specific_combos_;
    std::vector<int> board_ints_;

    QString selectedRange_;
    double brushWeight_ = 1.0;
    bool updatingText_ = false;
    bool isDragging_ = false;
    double dragTargetWeight_ = 1.0;
    bool dragModified_ = false;
};

#endif // RANGESELECTOR_H
