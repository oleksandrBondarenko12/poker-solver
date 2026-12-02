#include "board_card_dialog.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStyle>
#include <QVBoxLayout>
#include <QVariant>

BoardSelector::BoardSelector(QWidget *parent, const QString& initial_board)
    : QDialog(parent) {
    setWindowTitle("Select Board Cards (Preflop / Flop / Turn / River)");
    setModal(true);
    setMinimumSize(740, 430);
    resize(780, 450);

    setupUI();

    QStringList tokens = initial_board.trimmed().split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    for (const QString& tok : tokens) {
        if (tok.length() >= 2) {
            QString standard = tok.left(1).toUpper() + tok.mid(1, 1).toLower();
            if (card_buttons_.contains(standard) && !selected_cards_.contains(standard) && selected_cards_.size() < 5) {
                selected_cards_.append(standard);
            }
        }
    }
    updateCardDisplay();
}

void BoardSelector::setDynamicProperty(QWidget* w, const char* name, const QVariant& value) {
    if (!w) return;
    w->setProperty(name, value);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

QString BoardSelector::formatCardLabel(const QString& card_str) const {
    if (card_str.length() < 2) return card_str;
    const QStringList suitChars = {"s", "h", "d", "c"};
    const QStringList suitSymbols = {"♠", "♥", "♦", "♣"};
    QString rank = card_str.left(1).toUpper();
    QString suit = card_str.mid(1, 1).toLower();
    int idx = suitChars.indexOf(suit);
    return rank + (idx >= 0 ? suitSymbols[idx] : suit);
}

void BoardSelector::setupUI() {
    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(14);
    mainLayout->setContentsMargins(20, 18, 20, 18);

    // Header section
    QLabel *titleLabel = new QLabel("BOARD CARD SELECTOR (Click a filled slot below to remove)");
    titleLabel->setObjectName("sectionTitle");
    mainLayout->addWidget(titleLabel);

    // Structured Flop / Turn / River Slots Panel
    QFrame *slotsCard = new QFrame;
    slotsCard->setObjectName("cardPanel");
    QHBoxLayout *slotsLayout = new QHBoxLayout(slotsCard);
    slotsLayout->setContentsMargins(14, 12, 14, 12);
    slotsLayout->setSpacing(10);

    auto addGroupLabel = [&](const QString& text) {
        QLabel *lbl = new QLabel(text);
        lbl->setObjectName("sectionTitle");
        slotsLayout->addWidget(lbl);
    };

    addGroupLabel("FLOP");
    for (int i = 0; i < 3; ++i) {
        QPushButton *slot = new QPushButton(QString("F%1").arg(i + 1));
        slot->setProperty("cardSlot", true);
        slot->setCursor(Qt::PointingHandCursor);
        connect(slot, &QPushButton::clicked, this, [this, i]() { onSlotClicked(i); });
        slot_buttons_[i] = slot;
        slotsLayout->addWidget(slot);
    }

    slotsLayout->addSpacing(8);
    addGroupLabel("TURN");
    slot_buttons_[3] = new QPushButton("T");
    slot_buttons_[3]->setProperty("cardSlot", true);
    slot_buttons_[3]->setCursor(Qt::PointingHandCursor);
    connect(slot_buttons_[3], &QPushButton::clicked, this, [this]() { onSlotClicked(3); });
    slotsLayout->addWidget(slot_buttons_[3]);

    slotsLayout->addSpacing(8);
    addGroupLabel("RIVER");
    slot_buttons_[4] = new QPushButton("R");
    slot_buttons_[4]->setProperty("cardSlot", true);
    slot_buttons_[4]->setCursor(Qt::PointingHandCursor);
    connect(slot_buttons_[4], &QPushButton::clicked, this, [this]() { onSlotClicked(4); });
    slotsLayout->addWidget(slot_buttons_[4]);

    slotsLayout->addStretch();

    // Randomizers
    QPushButton *randomFlopBtn = new QPushButton("Random Flop");
    randomFlopBtn->setProperty("variant", "subtle");
    randomFlopBtn->setProperty("compact", true);
    connect(randomFlopBtn, &QPushButton::clicked, this, &BoardSelector::onRandomFlopClicked);
    slotsLayout->addWidget(randomFlopBtn);

    randomTurnBtn_ = new QPushButton("+ Turn");
    randomTurnBtn_->setProperty("variant", "subtle");
    randomTurnBtn_->setProperty("compact", true);
    connect(randomTurnBtn_, &QPushButton::clicked, this, &BoardSelector::onRandomTurnClicked);
    slotsLayout->addWidget(randomTurnBtn_);

    randomRiverBtn_ = new QPushButton("+ River");
    randomRiverBtn_->setProperty("variant", "subtle");
    randomRiverBtn_->setProperty("compact", true);
    connect(randomRiverBtn_, &QPushButton::clicked, this, &BoardSelector::onRandomRiverClicked);
    slotsLayout->addWidget(randomRiverBtn_);

    mainLayout->addWidget(slotsCard);

    statusLabel_ = new QLabel();
    mainLayout->addWidget(statusLabel_);

    // 4x13 Deck Matrix
    const QStringList ranks = {"A", "K", "Q", "J", "T", "9", "8", "7", "6", "5", "4", "3", "2"};
    const QStringList suits = {"s", "h", "d", "c"};
    const QStringList suitSymbols = {"♠", "♥", "♦", "♣"};

    QGridLayout *gridLayout = new QGridLayout();
    gridLayout->setSpacing(6);

    for (int s = 0; s < 4; ++s) {
        for (int r = 0; r < 13; ++r) {
            QString cardStr = ranks[r] + suits[s];
            QString displayStr = ranks[r] + suitSymbols[s];

            QPushButton *btn = new QPushButton(displayStr);
            btn->setMinimumSize(46, 38);
            btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
            btn->setCursor(Qt::PointingHandCursor);
            btn->setProperty("cardButton", true);
            btn->setProperty("cardSuit", suits[s]);
            btn->setProperty("cardSelected", false);

            connect(btn, &QPushButton::clicked, this, [this, cardStr]() {
                onCardClicked(cardStr);
            });

            card_buttons_[cardStr] = btn;
            gridLayout->addWidget(btn, s, r);
        }
    }
    mainLayout->addLayout(gridLayout, 1);

    // Bottom action bar
    QHBoxLayout *bottomLayout = new QHBoxLayout();
    bottomLayout->setSpacing(10);

    QPushButton *clearBtn = new QPushButton("Clear (Preflop)");
    clearBtn->setProperty("variant", "subtle");
    connect(clearBtn, &QPushButton::clicked, this, &BoardSelector::onClearClicked);
    bottomLayout->addWidget(clearBtn);

    bottomLayout->addStretch();

    QPushButton *cancelBtn = new QPushButton("Cancel");
    cancelBtn->setProperty("variant", "subtle");
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    bottomLayout->addWidget(cancelBtn);

    confirmButton_ = new QPushButton("Confirm Board");
    confirmButton_->setProperty("variant", "primary");
    connect(confirmButton_, &QPushButton::clicked, this, &BoardSelector::onConfirmClicked);
    bottomLayout->addWidget(confirmButton_);

    mainLayout->addLayout(bottomLayout);
}

void BoardSelector::onCardClicked(const QString& card_str) {
    if (selected_cards_.contains(card_str)) {
        selected_cards_.removeAll(card_str);
    } else {
        if (selected_cards_.size() >= 5) {
            return;
        }
        selected_cards_.append(card_str);
    }
    updateCardDisplay();
}

void BoardSelector::onSlotClicked(int slot_idx) {
    if (slot_idx >= 0 && slot_idx < selected_cards_.size()) {
        selected_cards_.removeAt(slot_idx);
        updateCardDisplay();
    }
}

void BoardSelector::onRandomFlopClicked() {
    QStringList allCards = card_buttons_.keys();
    selected_cards_.clear();
    while (selected_cards_.size() < 3 && !allCards.isEmpty()) {
        int idx = QRandomGenerator::global()->bounded(allCards.size());
        selected_cards_.append(allCards.takeAt(idx));
    }
    updateCardDisplay();
}

void BoardSelector::onRandomTurnClicked() {
    if (selected_cards_.size() < 3) {
        onRandomFlopClicked();
    }
    if (selected_cards_.size() == 3) {
        QStringList remaining;
        for (const QString& k : card_buttons_.keys()) {
            if (!selected_cards_.contains(k)) remaining.append(k);
        }
        if (!remaining.isEmpty()) {
            selected_cards_.append(remaining.at(QRandomGenerator::global()->bounded(remaining.size())));
        }
        updateCardDisplay();
    }
}

void BoardSelector::onRandomRiverClicked() {
    if (selected_cards_.size() < 4) {
        onRandomTurnClicked();
    }
    if (selected_cards_.size() == 4) {
        QStringList remaining;
        for (const QString& k : card_buttons_.keys()) {
            if (!selected_cards_.contains(k)) remaining.append(k);
        }
        if (!remaining.isEmpty()) {
            selected_cards_.append(remaining.at(QRandomGenerator::global()->bounded(remaining.size())));
        }
        updateCardDisplay();
    }
}

void BoardSelector::onClearClicked() {
    selected_cards_.clear();
    updateCardDisplay();
}

void BoardSelector::onConfirmClicked() {
    int n = selected_cards_.size();
    if (n == 0 || (n >= 3 && n <= 5)) {
        accept();
    }
}

QString BoardSelector::getSelectedBoard() const {
    return selected_cards_.join(" ");
}

void BoardSelector::updateCardDisplay() {
    for (auto it = card_buttons_.begin(); it != card_buttons_.end(); ++it) {
        bool selected = selected_cards_.contains(it.key());
        setDynamicProperty(it.value(), "cardSelected", selected);
    }

    const QStringList placeholders = {"F1", "F2", "F3", "T", "R"};
    for (int i = 0; i < 5; ++i) {
        QPushButton *slot = slot_buttons_[i];
        if (i < selected_cards_.size()) {
            QString cardStr = selected_cards_[i];
            slot->setText(formatCardLabel(cardStr));
            slot->setToolTip("Click to remove " + formatCardLabel(cardStr));
            setDynamicProperty(slot, "filled", true);
            setDynamicProperty(slot, "cardSuit", cardStr.right(1).toLower());
        } else {
            slot->setText(placeholders[i]);
            slot->setToolTip("");
            setDynamicProperty(slot, "filled", false);
            setDynamicProperty(slot, "cardSuit", QVariant());
        }
    }

    int count = selected_cards_.size();
    randomTurnBtn_->setEnabled(count <= 3);
    randomRiverBtn_->setEnabled(count <= 4);

    if (count == 0) {
        statusLabel_->setObjectName("badgeInfo");
        statusLabel_->setText("Preflop ready (0 board cards) — or pick 3–5 cards for Flop / Turn / River.");
        confirmButton_->setEnabled(true);
    } else if (count < 3) {
        statusLabel_->setObjectName("badgeWarning");
        statusLabel_->setText(QString("Selected %1 cards — select %2 more card(s) to complete a Flop, or Clear for Preflop.")
                                  .arg(count).arg(3 - count));
        confirmButton_->setEnabled(false);
    } else if (count == 3) {
        statusLabel_->setObjectName("badgeSuccess");
        statusLabel_->setText("Flop board ready (3 cards). Optional: add 1 card for Turn or 2 for River.");
        confirmButton_->setEnabled(true);
    } else if (count == 4) {
        statusLabel_->setObjectName("badgeSuccess");
        statusLabel_->setText("Turn board ready (4 cards). Optional: add 1 card for River.");
        confirmButton_->setEnabled(true);
    } else {
        statusLabel_->setObjectName("badgeSuccess");
        statusLabel_->setText("River board ready (5 cards). Complete board.");
        confirmButton_->setEnabled(true);
    }
    statusLabel_->style()->unpolish(statusLabel_);
    statusLabel_->style()->polish(statusLabel_);
}
