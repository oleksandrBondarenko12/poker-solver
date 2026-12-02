#include "range_matrix_dialog.h"
#include "poker_solver/ranges/range_syntax_parser.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSlider>
#include <QStandardPaths>
#include <QStyle>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextStream>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace {

enum RangeCellRoles {
    kWeightRole = Qt::UserRole + 1,
    kCellTypeRole = Qt::UserRole + 2 // 0 = pair, 1 = suited, 2 = offsuit
};

QString formatWeightSuffix(double w) {
    if (w >= 0.995) return {};
    QString num = QString::number(w, 'f', 2);
    while (num.contains('.') && (num.endsWith('0') || num.endsWith('.'))) {
        bool done = num.endsWith('.');
        num.chop(1);
        if (done) break;
    }
    return ":" + num;
}

} // namespace

void RangeCellDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    QRect rect = option.rect;
    double weight = std::clamp(index.data(kWeightRole).toDouble(), 0.0, 1.0);
    int cellType = index.data(kCellTypeRole).toInt();
    QString label = index.data(Qt::DisplayRole).toString();

    QColor baseColor = (cellType == 0) ? QColor("#1E293B")
                     : (cellType == 1) ? QColor("#243247")
                                       : QColor("#2D3748");
    painter->fillRect(rect, baseColor);

    if (weight > 0.005) {
        int fillH = std::max(2, static_cast<int>(std::round(weight * rect.height())));
        QRect fillRect(rect.x(), rect.bottom() - fillH + 1, rect.width(), fillH);
        QColor fillColor = (weight >= 0.995) ? QColor("#2563EB") : QColor("#D97706");
        painter->fillRect(fillRect, fillColor);
    }

    // Text
    QFont f = painter->font();
    bool showPct = (weight > 0.005 && weight < 0.995 && rect.height() >= 30);
    f.setPointSize(showPct ? 8 : 9);
    f.setBold(weight > 0.005);
    painter->setFont(f);

    QColor textColor = (weight > 0.005) ? QColor("#FFFFFF") : QColor("#CBD5E1");
    if (showPct) {
        painter->setPen(QColor(0, 0, 0, 170));
        painter->drawText(rect.adjusted(1, 1, 0, -rect.height() / 2 + 2), Qt::AlignCenter, label);
        painter->setPen(textColor);
        painter->drawText(rect.adjusted(0, 0, 0, -rect.height() / 2 + 2), Qt::AlignCenter, label);

        f.setPointSize(7);
        f.setBold(false);
        painter->setFont(f);
        QString pctStr = QString("%1%").arg(static_cast<int>(std::round(weight * 100.0)));
        painter->setPen(QColor("#FEF3C7"));
        painter->drawText(rect.adjusted(0, rect.height() / 2 - 2, 0, 0), Qt::AlignCenter, pctStr);
    } else {
        painter->setPen(QColor(0, 0, 0, 160));
        painter->drawText(rect.adjusted(1, 1, 1, 1), Qt::AlignCenter, label);
        painter->setPen(textColor);
        painter->drawText(rect, Qt::AlignCenter, label);
    }

    // Grid border
    painter->setPen(QColor("#111827"));
    painter->drawRect(rect);

    painter->restore();
}

RangeSelector::RangeSelector(QWidget *parent, bool isIP, std::vector<int> board_ints)
    : QDialog(parent), board_ints_(std::move(board_ints))
{
    for (auto& row : weights_) row.fill(0.0);
    setWindowTitle(QString("Range Selector — %1").arg(isIP ? "IP (In Position)" : "OOP (Out of Position)"));
    setMinimumSize(720, 760);
    resize(780, 840);
    setupUI(isIP);
}

void RangeSelector::setupUI(bool isIP) {
    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(12);
    mainLayout->setContentsMargins(16, 16, 16, 16);

    // Top bar: Title + Stats + Presets
    QFrame *topCard = new QFrame;
    topCard->setObjectName("cardPanel");
    QHBoxLayout *topLayout = new QHBoxLayout(topCard);
    topLayout->setContentsMargins(12, 10, 12, 10);
    topLayout->setSpacing(10);

    QLabel *roleBadge = new QLabel(isIP ? "IP RANGE" : "OOP RANGE");
    roleBadge->setObjectName("badgeInfo");
    topLayout->addWidget(roleBadge);

    statsLabel = new QLabel("0.0 combos (0.0%)");
    statsLabel->setObjectName("badgeSuccess");
    topLayout->addWidget(statsLabel);

    topLayout->addStretch();

    QLabel *presetLbl = new QLabel("Preset:");
    presetLbl->setObjectName("mutedLabel");
    topLayout->addWidget(presetLbl);

    presetCombo = new QComboBox;
    presetCombo->addItems({
        "Select Preset…",
        "BTN Open (~43%)",
        "CO Open (~27%)",
        "BB Defend (~48%)",
        "3-Bet Polar (~11%)",
        "All Pairs",
        "All Broadways",
        "Full Range (100%)"
    });
    connect(presetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &RangeSelector::onPresetSelected);
    topLayout->addWidget(presetCombo);
    mainLayout->addWidget(topCard);

    // Range Text Input Area
    rangeText = new QTextEdit;
    rangeText->setPlaceholderText("Enter comma-separated hands (e.g. AA,KK,QQ:0.5,AKs,AKo:0.75,AcKc)");
    rangeText->setStyleSheet("font-family: monospace; font-size: 12px;");
    rangeText->setMaximumHeight(78);
    connect(rangeText, &QTextEdit::textChanged, this, &RangeSelector::updateRangeFromText);
    mainLayout->addWidget(rangeText);

    // Paint Weight Slider + Quick Weight Chips
    QFrame *brushCard = new QFrame;
    brushCard->setObjectName("cardPanel");
    QHBoxLayout *sliderLayout = new QHBoxLayout(brushCard);
    sliderLayout->setContentsMargins(12, 8, 12, 8);
    sliderLayout->setSpacing(8);

    sliderValueLabel = new QLabel("Brush Weight: 100%");
    sliderValueLabel->setMinimumWidth(130);
    sliderValueLabel->setStyleSheet("color: #93C5FD; font-weight: 600;");
    sliderLayout->addWidget(sliderValueLabel);

    rangeSlider = new QSlider(Qt::Horizontal);
    rangeSlider->setRange(0, 100);
    rangeSlider->setValue(100);
    connect(rangeSlider, &QSlider::valueChanged, this, &RangeSelector::onSliderValueChanged);
    sliderLayout->addWidget(rangeSlider, 1);

    for (int pct : {25, 50, 75, 100}) {
        QPushButton *chip = new QPushButton(QString("%1%").arg(pct));
        chip->setProperty("variant", "subtle");
        chip->setProperty("compact", true);
        connect(chip, &QPushButton::clicked, this, [this, pct]() {
            rangeSlider->setValue(pct);
        });
        sliderLayout->addWidget(chip);
    }
    mainLayout->addWidget(brushCard);

    // Matrix Instructions + 13x13 Table
    QLabel *hintLabel = new QLabel("Left-click or drag to paint brush weight • Right-click or drag to erase");
    hintLabel->setObjectName("mutedLabel");
    mainLayout->addWidget(hintLabel);

    setupRangeTable();
    mainLayout->addWidget(rangeTable, 1);

    // Action Buttons
    QHBoxLayout *buttonLayout = new QHBoxLayout;
    buttonLayout->setSpacing(8);

    QPushButton *clearButton = new QPushButton("Clear");
    QPushButton *importButton = new QPushButton("Import…");
    QPushButton *exportButton = new QPushButton("Export…");
    QPushButton *folderButton = new QPushButton("Open Folder");
    QPushButton *cancelButton = new QPushButton("Cancel");
    confirmButton = new QPushButton("Confirm Range");

    clearButton->setProperty("variant", "subtle");
    importButton->setProperty("variant", "subtle");
    exportButton->setProperty("variant", "subtle");
    folderButton->setProperty("variant", "subtle");
    cancelButton->setProperty("variant", "subtle");
    confirmButton->setProperty("variant", "primary");

    connect(clearButton, &QPushButton::clicked, this, &RangeSelector::clearRange);
    connect(importButton, &QPushButton::clicked, this, &RangeSelector::importRange);
    connect(exportButton, &QPushButton::clicked, this, &RangeSelector::exportRange);
    connect(folderButton, &QPushButton::clicked, this, &RangeSelector::openRangeFolder);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(confirmButton, &QPushButton::clicked, this, &RangeSelector::confirmSelection);

    buttonLayout->addWidget(clearButton);
    buttonLayout->addWidget(importButton);
    buttonLayout->addWidget(exportButton);
    buttonLayout->addWidget(folderButton);
    buttonLayout->addStretch();
    buttonLayout->addWidget(cancelButton);
    buttonLayout->addWidget(confirmButton);
    mainLayout->addLayout(buttonLayout);
}

void RangeSelector::setupRangeTable() {
    rangeTable = new QTableWidget(13, 13, this);
    rangeTable->setHorizontalHeaderLabels(ranks);
    rangeTable->setVerticalHeaderLabels(ranks);
    rangeTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    rangeTable->setSelectionMode(QAbstractItemView::NoSelection);
    rangeTable->setFocusPolicy(Qt::NoFocus);
    rangeTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rangeTable->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    for (int i = 0; i < 13; i++) {
        for (int j = 0; j < 13; j++) {
            QTableWidgetItem *item = new QTableWidgetItem(getCellId(i, j));
            item->setTextAlignment(Qt::AlignCenter);
            item->setData(kWeightRole, 0.0);
            int cellType = (i == j) ? 0 : (i < j ? 1 : 2);
            item->setData(kCellTypeRole, cellType);
            rangeTable->setItem(i, j, item);
        }
    }

    cellDelegate = new RangeCellDelegate(this);
    rangeTable->setItemDelegate(cellDelegate);
    rangeTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    rangeTable->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    rangeTable->viewport()->installEventFilter(this);

    updateTableCellSizes();
}

void RangeSelector::updateTableCellSizes() {
    if (!rangeTable || !rangeTable->viewport()) return;
    int availW = rangeTable->viewport()->width();
    int availH = rangeTable->viewport()->height();
    int avail = (availH > 40) ? std::min(availW, availH) : availW;
    int cellSize = std::max(28, avail / 13);
    for (int i = 0; i < 13; ++i) {
        rangeTable->setColumnWidth(i, cellSize);
        rangeTable->setRowHeight(i, cellSize);
    }
}

bool RangeSelector::eventFilter(QObject *obj, QEvent *event) {
    if (rangeTable && obj == rangeTable->viewport()) {
        if (event->type() == QEvent::Resize) {
            updateTableCellSizes();
        } else if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent*>(event);
            QModelIndex idx = rangeTable->indexAt(me->pos());
            if (idx.isValid()) {
                int r = idx.row();
                int c = idx.column();
                isDragging_ = true;
                dragModified_ = false;
                if (me->button() == Qt::RightButton) {
                    dragTargetWeight_ = 0.0;
                } else if (me->button() == Qt::LeftButton) {
                    double cur = weights_[r][c];
                    dragTargetWeight_ = (std::abs(cur - brushWeight_) < 0.01) ? 0.0 : brushWeight_;
                }
                paintCell(r, c, dragTargetWeight_);
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && isDragging_) {
            auto *me = static_cast<QMouseEvent*>(event);
            QModelIndex idx = rangeTable->indexAt(me->pos());
            if (idx.isValid()) {
                paintCell(idx.row(), idx.column(), dragTargetWeight_);
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            if (isDragging_) {
                isDragging_ = false;
                if (dragModified_) {
                    syncTableToText();
                }
                return true;
            }
        }
    }
    return QDialog::eventFilter(obj, event);
}

void RangeSelector::paintCell(int row, int column, double weight) {
    if (row < 0 || row >= 13 || column < 0 || column >= 13) return;
    double clamped = (weight <= 0.005) ? 0.0 : std::clamp(weight, 0.0, 1.0);
    if (std::abs(weights_[row][column] - clamped) < 0.004) return;

    weights_[row][column] = clamped;
    if (QTableWidgetItem *item = rangeTable->item(row, column)) {
        item->setData(kWeightRole, clamped);
    }
    rangeTable->viewport()->update();
    dragModified_ = true;
    syncTableToText();
}

QString RangeSelector::getCellId(int row, int column) const {
    if (row == column) return ranks[row] + ranks[column];
    if (row < column) return ranks[row] + ranks[column] + "s";
    return ranks[column] + ranks[row] + "o";
}

void RangeSelector::onSliderValueChanged(int value) {
    brushWeight_ = value / 100.0;
    sliderValueLabel->setText(QString("Brush Weight: %1%").arg(value));
}

void RangeSelector::syncTableToText() {
    if (updatingText_) return;
    updatingText_ = true;

    QStringList tokens;
    for (int i = 0; i < 13; ++i) {
        for (int j = 0; j < 13; ++j) {
            double w = weights_[i][j];
            if (w > 0.005) {
                tokens.append(getCellId(i, j) + formatWeightSuffix(w));
            }
        }
    }
    for (const QString& specific : extra_specific_combos_) {
        tokens.append(specific);
    }

    selectedRange_ = tokens.join(",");
    rangeText->setPlainText(selectedRange_);
    updatingText_ = false;
    updateValidationAndStats();
}

void RangeSelector::syncTextToTable() {
    for (auto& row : weights_) row.fill(0.0);
    extra_specific_combos_.clear();

    QMap<QString, std::pair<int, int>> idToPos;
    for (int i = 0; i < 13; ++i) {
        for (int j = 0; j < 13; ++j) {
            idToPos[getCellId(i, j).toUpper()] = {i, j};
        }
    }

    QString text = rangeText->toPlainText();
    QStringList tokens = text.split(QRegularExpression("[,\\s]+"), Qt::SkipEmptyParts);
    for (const QString& rawTok : tokens) {
        QString tok = rawTok.trimmed();
        if (tok.isEmpty()) continue;

        QString handPart = tok;
        double weight = 1.0;
        int colonIdx = tok.indexOf(':');
        if (colonIdx >= 0) {
            handPart = tok.left(colonIdx).trimmed();
            bool ok = false;
            double parsedW = tok.mid(colonIdx + 1).trimmed().toDouble(&ok);
            weight = ok ? std::clamp(parsedW, 0.0, 1.0) : 1.0;
        }

        if (handPart.length() == 2 && handPart[0].toUpper() == handPart[1].toUpper()) {
            QString key = handPart.toUpper();
            if (idToPos.contains(key)) {
                auto pos = idToPos[key];
                weights_[pos.first][pos.second] = (weight <= 0.005) ? 0.0 : weight;
            }
        } else if (handPart.length() == 3) {
            QString norm = handPart.left(2).toUpper() + handPart.right(1).toLower();
            QString key = norm.toUpper();
            if (idToPos.contains(key)) {
                auto pos = idToPos[key];
                weights_[pos.first][pos.second] = (weight <= 0.005) ? 0.0 : weight;
            } else {
                // Handle reversed rank order like "KAs"
                QString rev = QString(handPart[1]).toUpper() + QString(handPart[0]).toUpper() + handPart.right(1).toUpper();
                if (idToPos.contains(rev)) {
                    auto pos = idToPos[rev];
                    weights_[pos.first][pos.second] = (weight <= 0.005) ? 0.0 : weight;
                }
            }
        } else if (handPart.length() == 4) {
            extra_specific_combos_.append(tok);
        }
    }

    for (int i = 0; i < 13; ++i) {
        for (int j = 0; j < 13; ++j) {
            if (QTableWidgetItem *item = rangeTable->item(i, j)) {
                item->setData(kWeightRole, weights_[i][j]);
            }
        }
    }
    rangeTable->viewport()->update();
    updateValidationAndStats();
}

void RangeSelector::updateValidationAndStats() {
    QString text = rangeText->toPlainText().trimmed();
    if (text.isEmpty()) {
        statsLabel->setObjectName("badgeWarning");
        statsLabel->setText("0.0 combos (0.0%) — Empty range");
        statsLabel->style()->unpolish(statsLabel);
        statsLabel->style()->polish(statsLabel);
        rangeText->setProperty("invalid", false);
        rangeText->style()->unpolish(rangeText);
        rangeText->style()->polish(rangeText);
        confirmButton->setEnabled(false);
        return;
    }

    try {
        auto all_hands = poker_solver::ranges::PrivateRangeConverter::StringToPrivateHands(
            text.toStdString(), {});
        double weightedTotal = 0.0;
        for (const auto& h : all_hands) weightedTotal += h.weight();
        double pct = (weightedTotal / 1326.0) * 100.0;

        QString statStr = QString("%1 combos (%2%)")
                              .arg(weightedTotal, 0, 'f', 1)
                              .arg(pct, 0, 'f', 1);

        if (!board_ints_.empty()) {
            auto live_hands = poker_solver::ranges::PrivateRangeConverter::StringToPrivateHands(
                text.toStdString(), board_ints_);
            double liveWeighted = 0.0;
            for (const auto& h : live_hands) liveWeighted += h.weight();
            statStr += QString(" • %1 live on board").arg(liveWeighted, 0, 'f', 1);
        }

        statsLabel->setObjectName(weightedTotal > 0.0 ? "badgeSuccess" : "badgeWarning");
        statsLabel->setText(statStr);
        statsLabel->style()->unpolish(statsLabel);
        statsLabel->style()->polish(statsLabel);

        rangeText->setProperty("invalid", false);
        rangeText->style()->unpolish(rangeText);
        rangeText->style()->polish(rangeText);
        confirmButton->setEnabled(weightedTotal > 0.0);
    } catch (const std::exception& e) {
        statsLabel->setObjectName("badgeError");
        statsLabel->setText(QString("Syntax Error: %1").arg(e.what()));
        statsLabel->style()->unpolish(statsLabel);
        statsLabel->style()->polish(statsLabel);

        rangeText->setProperty("invalid", true);
        rangeText->style()->unpolish(rangeText);
        rangeText->style()->polish(rangeText);
        confirmButton->setEnabled(false);
    }
}

void RangeSelector::setSelectedRange(const QString& range) {
    selectedRange_ = range.trimmed();
    updatingText_ = true;
    rangeText->setPlainText(selectedRange_);
    updatingText_ = false;
    syncTextToTable();
}

void RangeSelector::confirmSelection() {
    selectedRange_ = rangeText->toPlainText().trimmed();
    accept();
}

void RangeSelector::clearRange() {
    updatingText_ = true;
    rangeText->clear();
    selectedRange_.clear();
    extra_specific_combos_.clear();
    for (auto& row : weights_) row.fill(0.0);
    for (int i = 0; i < 13; ++i) {
        for (int j = 0; j < 13; ++j) {
            if (QTableWidgetItem *item = rangeTable->item(i, j)) {
                item->setData(kWeightRole, 0.0);
            }
        }
    }
    rangeTable->viewport()->update();
    updatingText_ = false;
    updateValidationAndStats();
}

QString RangeSelector::getRangesDirectory() const {
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty()) base = QDir::homePath() + "/.pokersolver";
    QString dirPath = base + "/ranges";
    QDir().mkpath(dirPath);
    return dirPath;
}

void RangeSelector::exportRange() {
    QString content = rangeText->toPlainText().trimmed();
    if (content.isEmpty()) {
        QMessageBox::information(this, "Export Range", "The current range is empty.");
        return;
    }
    QString path = QFileDialog::getSaveFileName(
        this, "Export Range", getRangesDirectory() + "/range.txt",
        "Range Files (*.txt);;All Files (*)");
    if (path.isEmpty()) return;

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, "Export Failed", "Could not write to: " + path);
        return;
    }
    QTextStream out(&f);
    out << content;
}

void RangeSelector::importRange() {
    QString path = QFileDialog::getOpenFileName(
        this, "Import Range", getRangesDirectory(),
        "Range Files (*.txt);;All Files (*)");
    if (path.isEmpty()) return;

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(this, "Import Failed", "Could not read: " + path);
        return;
    }
    QString text = QString::fromUtf8(f.readAll()).trimmed();
    setSelectedRange(text);
}

void RangeSelector::openRangeFolder() {
    QDesktopServices::openUrl(QUrl::fromLocalFile(getRangesDirectory()));
}

void RangeSelector::onPresetSelected(int index) {
    if (index <= 0) return;

    QString preset;
    switch (index) {
        case 1: // BTN Open (~43%)
            preset = "AA,KK,QQ,JJ,TT,99,88,77,66,55,44,33,22,"
                     "AKs,AQs,AJs,ATs,A9s,A8s,A7s,A6s,A5s,A4s,A3s,A2s,"
                     "KQs,KJs,KTs,K9s,K8s,K7s,K6s,K5s,K4s,"
                     "QJs,QTs,Q9s,Q8s,Q7s,JTs,J9s,J8s,T9s,T8s,98s,97s,87s,86s,76s,75s,65s,64s,54s,"
                     "AKo,AQo,AJo,ATo,A9o,A8o,KQo,KJo,KTo,K9o,QJo,QTo,JTo";
            break;
        case 2: // CO Open (~27%)
            preset = "AA,KK,QQ,JJ,TT,99,88,77,66,55,44,"
                     "AKs,AQs,AJs,ATs,A9s,A8s,A7s,A5s,A4s,"
                     "KQs,KJs,KTs,K9s,QJs,QTs,Q9s,JTs,J9s,T9s,98s,87s,76s,65s,"
                     "AKo,AQo,AJo,ATo,KQo,KJo,QJo";
            break;
        case 3: // BB Defend (~48%)
            preset = "AA:0.25,KK:0.25,QQ:0.5,JJ:0.75,TT,99,88,77,66,55,44,33,22,"
                     "AKs:0.25,AQs:0.5,AJs,ATs,A9s,A8s,A7s,A6s,A5s,A4s,A3s,A2s,"
                     "KQs,KJs,KTs,K9s,K8s,K7s,K6s,K5s,K4s,K3s,K2s,"
                     "QJs,QTs,Q9s,Q8s,Q7s,Q6s,JTs,J9s,J8s,J7s,T9s,T8s,T7s,"
                     "98s,97s,87s,86s,76s,75s,65s,64s,54s,53s,43s,"
                     "AKo:0.25,AQo:0.75,AJo,ATo,A9o,A8o,A7o:0.5,KQo,KJo,KTo,K9o,QJo,QTo,JTo,T9o";
            break;
        case 4: // 3-Bet Polar (~11%)
            preset = "AA,KK,QQ,JJ,TT:0.5,AKs,AQs,AJs:0.5,A5s,A4s,KQs,KJs:0.5,76s:0.5,65s:0.5,AKo,AQo:0.5";
            break;
        case 5: // All Pairs
            preset = "AA,KK,QQ,JJ,TT,99,88,77,66,55,44,33,22";
            break;
        case 6: // All Broadways
            preset = "AA,KK,QQ,JJ,TT,AKs,AQs,AJs,ATs,KQs,KJs,KTs,QJs,QTs,JTs,"
                     "AKo,AQo,AJo,ATo,KQo,KJo,KTo,QJo,QTo,JTo";
            break;
        case 7: { // Full Range (100%)
            QStringList allCells;
            for (int i = 0; i < 13; ++i) {
                for (int j = 0; j < 13; ++j) {
                    allCells.append(getCellId(i, j));
                }
            }
            preset = allCells.join(",");
            break;
        }
        default:
            break;
    }

    if (!preset.isEmpty()) {
        setSelectedRange(preset);
    }
    presetCombo->setCurrentIndex(0);
}

void RangeSelector::updateRangeFromText() {
    if (updatingText_) return;
    updatingText_ = true;
    selectedRange_ = rangeText->toPlainText().trimmed();
    syncTextToTable();
    updatingText_ = false;
}
