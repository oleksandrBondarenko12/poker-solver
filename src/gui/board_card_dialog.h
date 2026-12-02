#ifndef BOARDSELECTOR_H
#define BOARDSELECTOR_H

#include <QDialog>
#include <QMap>
#include <QString>
#include <QStringList>
#include <array>

class QPushButton;
class QLabel;

class BoardSelector : public QDialog {
    Q_OBJECT

public:
    explicit BoardSelector(QWidget *parent = nullptr, const QString& initial_board = "");

    QString getSelectedBoard() const;

private slots:
    void onCardClicked(const QString& card_str);
    void onSlotClicked(int slot_idx);
    void onRandomFlopClicked();
    void onRandomTurnClicked();
    void onRandomRiverClicked();
    void onClearClicked();
    void onConfirmClicked();

private:
    void setupUI();
    void updateCardDisplay();
    void setDynamicProperty(QWidget* w, const char* name, const QVariant& value);
    QString formatCardLabel(const QString& card_str) const;

    QStringList selected_cards_;
    QMap<QString, QPushButton*> card_buttons_;
    std::array<QPushButton*, 5> slot_buttons_{};
    QLabel *statusLabel_;
    QPushButton *randomTurnBtn_;
    QPushButton *randomRiverBtn_;
    QPushButton *confirmButton_;
};

#endif // BOARDSELECTOR_H
