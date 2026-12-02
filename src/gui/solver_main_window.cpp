#include "solver_main_window.h"
#include "board_card_dialog.h"
#include "gto_strategy_explorer.h"
#include "range_matrix_dialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleValidator>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMetaType>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QSizePolicy>
#include <QStyle>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>

#include "poker_solver/core/poker_card.h"
#include "poker_solver/ranges/range_syntax_parser.h"
#include "poker_solver/solver/public_chance_cfr_solver.h"
#include "poker_solver/tree/extensive_game_tree.h"
#include "poker_solver/tree/scenario_game_rule.h"

namespace {

QString formatDurationMs(qint64 ms) {
    qint64 totalSec = ms / 1000;
    qint64 mins = totalSec / 60;
    qint64 secs = totalSec % 60;
    return QString("%1:%2").arg(mins, 2, 10, QChar('0')).arg(secs, 2, 10, QChar('0'));
}

} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    qRegisterMetaType<std::shared_ptr<const nlohmann::json>>(
        "std::shared_ptr<const nlohmann::json>");

    ipRange_ = "AA,KK,QQ,JJ,TT,99,88,AKs,AQs,AJs,ATs,KQs,KJs,AKo,AQo";
    oopRange_ = "AA,KK,QQ,JJ,TT,99,88,77,66,AKs,AQs,KQs,QJs,JTs,T9s,AKo,AQo";

    setWindowTitle("PokerSolver — GTO Equilibrium Solver");
    elapsedTickTimer_ = new QTimer(this);
    elapsedTickTimer_->setInterval(500);
    connect(elapsedTickTimer_, &QTimer::timeout, this, &MainWindow::onElapsedTimerTick);

    setupUI();
    updateBoardPreviewAndCombos();
    updateSprDisplay();
    updateActionButtonsState();
}

MainWindow::~MainWindow() {
    if (solverWorker_) {
        solverWorker_->requestStop();
    }
    if (solverThread_) {
        solverThread_->quit();
        solverThread_->wait();
    }
    if (ioThread_) {
        ioThread_->quit();
        ioThread_->wait();
    }
}

void MainWindow::setupUI() {
    QScrollArea *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    QWidget *centralWidget = new QWidget(scrollArea);
    scrollArea->setWidget(centralWidget);
    setCentralWidget(scrollArea);

    QVBoxLayout *mainLayout = new QVBoxLayout(centralWidget);
    mainLayout->setSpacing(14);
    mainLayout->setContentsMargins(18, 18, 18, 18);

    // Header
    QFrame *headerContainer = new QFrame;
    headerContainer->setObjectName("header");
    QHBoxLayout *headerLayout = new QHBoxLayout(headerContainer);
    headerLayout->setContentsMargins(16, 12, 16, 12);
    headerLayout->setSpacing(12);

    QVBoxLayout *titleCol = new QVBoxLayout;
    titleCol->setSpacing(2);
    QLabel *header = new QLabel("Solver Strategy Parameters");
    header->setObjectName("headerTitle");
    QLabel *subtitle = new QLabel("Configure ranges, board texture, betting tree geometry, and CFR engine settings");
    subtitle->setObjectName("headerSubtitle");
    titleCol->addWidget(header);
    titleCol->addWidget(subtitle);
    headerLayout->addLayout(titleCol, 1);

    QLabel *presetLbl = new QLabel("Spot Preset:");
    presetLbl->setObjectName("sectionTitle");
    headerLayout->addWidget(presetLbl);

    spotPresetCombo = new QComboBox;
    spotPresetCombo->addItems({
        "Custom",
        "SRP 100bb (Pot 50 / Stack 200)",
        "3-Bet Pot 100bb (Pot 120 / Stack 170)",
        "4-Bet Pot 100bb (Pot 240 / Stack 110)",
        "Short Stack (Pot 40 / Stack 60)"
    });
    spotPresetCombo->setCurrentIndex(1);
    connect(spotPresetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onSpotPresetChanged);
    headerLayout->addWidget(spotPresetCombo);
    mainLayout->addWidget(headerContainer);

    // Configuration Container (disabled cleanly while solving)
    configContainer_ = new QWidget;
    QVBoxLayout *cfgOuterLayout = new QVBoxLayout(configContainer_);
    cfgOuterLayout->setContentsMargins(0, 0, 0, 0);
    cfgOuterLayout->setSpacing(14);

    // Range Selection Section
    QHBoxLayout *rangeHeaderRow = new QHBoxLayout;
    QLabel *rangeLabel = new QLabel("RANGE SELECTION");
    rangeLabel->setObjectName("sectionTitle");
    rangeHeaderRow->addWidget(rangeLabel);
    rangeHeaderRow->addStretch();

    copyRangeButton = new QPushButton("Copy Range IP → OOP");
    copyRangeButton->setProperty("variant", "subtle");
    copyRangeButton->setProperty("compact", true);
    swapRangesButton = new QPushButton("Swap IP ↔ OOP");
    swapRangesButton->setProperty("variant", "subtle");
    swapRangesButton->setProperty("compact", true);
    rangeHeaderRow->addWidget(copyRangeButton);
    rangeHeaderRow->addWidget(swapRangesButton);
    cfgOuterLayout->addLayout(rangeHeaderRow);

    QHBoxLayout *rangeLayout = new QHBoxLayout;
    rangeLayout->setSpacing(12);
    selectIPButton = new QPushButton("IP Range");
    selectOOPButton = new QPushButton("OOP Range");
    selectIPButton->setProperty("variant", "subtle");
    selectOOPButton->setProperty("variant", "subtle");
    selectIPButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    selectOOPButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    rangeLayout->addWidget(selectIPButton, 1);
    rangeLayout->addWidget(selectOOPButton, 1);
    cfgOuterLayout->addLayout(rangeLayout);

    // Board Input Section
    QFrame *boardCard = new QFrame;
    boardCard->setObjectName("cardPanel");
    QVBoxLayout *boardCardLayout = new QVBoxLayout(boardCard);
    boardCardLayout->setContentsMargins(12, 10, 12, 10);
    boardCardLayout->setSpacing(8);

    QHBoxLayout *boardHeaderRow = new QHBoxLayout;
    QLabel *boardLabel = new QLabel("BOARD (0 cards = Preflop, 3 = Flop, 4 = Turn, 5 = River)");
    boardLabel->setObjectName("sectionTitle");
    boardHeaderRow->addWidget(boardLabel);
    boardHeaderRow->addStretch();
    boardPreviewLabel = new QLabel;
    boardPreviewLabel->setTextFormat(Qt::RichText);
    boardHeaderRow->addWidget(boardPreviewLabel);
    boardCardLayout->addLayout(boardHeaderRow);

    QHBoxLayout *boardLayout = new QHBoxLayout;
    boardLayout->setSpacing(10);
    boardInput = new QLineEdit("5d 9h 4s");
    boardInput->setPlaceholderText("e.g. 5d 9h 4s (or leave empty for Preflop)");
    boardInput->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    selectBoardButton = new QPushButton("Select Board Cards…");
    selectBoardButton->setProperty("variant", "subtle");
    boardLayout->addWidget(boardInput, 1);
    boardLayout->addWidget(selectBoardButton);
    boardCardLayout->addLayout(boardLayout);
    cfgOuterLayout->addWidget(boardCard);

    // IP Street Controls Grid
    QGridLayout *streetLayout = new QGridLayout;
    streetLayout->setSpacing(12);
    streetLayout->addWidget(createStreetControls("Flop IP", flopIP, false), 0, 0);
    streetLayout->addWidget(createStreetControls("Turn IP", turnIP, false), 0, 1);
    streetLayout->addWidget(createStreetControls("River IP", riverIP, false), 0, 2);
    for (int i = 0; i < 3; ++i) {
        streetLayout->setColumnStretch(i, 1);
    }
    cfgOuterLayout->addLayout(streetLayout);

    // Copy Bet Sizes Button
    QPushButton *copySizesButton = new QPushButton("Copy Bet Sizes IP → OOP");
    copySizesButton->setProperty("variant", "subtle");
    cfgOuterLayout->addWidget(copySizesButton);

    // OOP Street Controls Grid (includes Turn/River Donk Bet support)
    QGridLayout *oopLayout = new QGridLayout;
    oopLayout->setSpacing(12);
    oopLayout->addWidget(createStreetControls("Flop OOP", flopOOP, false), 0, 0);
    oopLayout->addWidget(createStreetControls("Turn OOP", turnOOP, true), 0, 1);
    oopLayout->addWidget(createStreetControls("River OOP", riverOOP, true), 0, 2);
    for (int i = 0; i < 3; ++i) {
        oopLayout->setColumnStretch(i, 1);
    }
    cfgOuterLayout->addLayout(oopLayout);

    // Pot, Stacks & Tree Settings Card
    QFrame *treeConfigCard = new QFrame;
    treeConfigCard->setObjectName("cardPanel");
    QVBoxLayout *treeCardLayout = new QVBoxLayout(treeConfigCard);
    treeCardLayout->setContentsMargins(14, 12, 14, 12);
    treeCardLayout->setSpacing(10);

    QLabel *treeTitle = new QLabel("GAME & TREE PARAMETERS");
    treeTitle->setObjectName("sectionTitle");
    treeCardLayout->addWidget(treeTitle);

    QGridLayout *configLayout = new QGridLayout;
    configLayout->setSpacing(10);

    potInput = new QLineEdit("50");
    potInput->setValidator(new QDoubleValidator(0.01, 1e7, 2, this));
    effectiveStackInput = new QLineEdit("200");
    effectiveStackInput->setValidator(new QDoubleValidator(0.01, 1e7, 2, this));
    sprLabel = new QLabel("SPR: 4.00");
    sprLabel->setObjectName("badgeInfo");

    raiseLimitInput = new QLineEdit("3");
    raiseLimitInput->setValidator(new QIntValidator(0, 20, this));
    allinThresholdInput = new QLineEdit("0.67");
    allinThresholdInput->setValidator(new QDoubleValidator(0.01, 1.0, 3, this));

    configLayout->addWidget(new QLabel("Initial Pot:"), 0, 0);
    configLayout->addWidget(potInput, 0, 1);
    configLayout->addWidget(new QLabel("Effective Stack:"), 0, 2);
    configLayout->addWidget(effectiveStackInput, 0, 3);
    configLayout->addWidget(sprLabel, 0, 4);

    configLayout->addWidget(new QLabel("Raise Limit / Street:"), 1, 0);
    configLayout->addWidget(raiseLimitInput, 1, 1);
    configLayout->addWidget(new QLabel("All-In Threshold (0–1]:"), 1, 2);
    configLayout->addWidget(allinThresholdInput, 1, 3);

    QLabel *isoBadge = new QLabel("Suit Isomorphism: Active");
    isoBadge->setObjectName("badgeInfo");
    isoBadge->setToolTip("Canonical flop/turn/river suit isomorphism is automatically active in the solver.");
    configLayout->addWidget(isoBadge, 1, 4);

    configLayout->setColumnStretch(1, 1);
    configLayout->setColumnStretch(3, 1);
    treeCardLayout->addLayout(configLayout);

    QHBoxLayout *treeBtnRow = new QHBoxLayout;
    treeBtnRow->setSpacing(10);
    buildTreeButton = new QPushButton("Build Tree");
    estimateMemoryButton = new QPushButton("Estimate Solving Memory");
    buildTreeButton->setProperty("variant", "subtle");
    estimateMemoryButton->setProperty("variant", "subtle");
    treeBtnRow->addWidget(buildTreeButton, 1);
    treeBtnRow->addWidget(estimateMemoryButton, 1);
    treeCardLayout->addLayout(treeBtnRow);
    cfgOuterLayout->addWidget(treeConfigCard);

    // Engine & Stopping Parameters Card
    QFrame *engineCard = new QFrame;
    engineCard->setObjectName("cardPanel");
    QVBoxLayout *engineCardLayout = new QVBoxLayout(engineCard);
    engineCardLayout->setContentsMargins(14, 12, 14, 12);
    engineCardLayout->setSpacing(10);

    QLabel *engineTitle = new QLabel("CFR SOLVER PARAMETERS");
    engineTitle->setObjectName("sectionTitle");
    engineCardLayout->addWidget(engineTitle);

    QGridLayout *solverLayout = new QGridLayout;
    solverLayout->setSpacing(10);

    iterationsInput = new QLineEdit("200");
    iterationsInput->setValidator(new QIntValidator(1, 1000000, this));

    exploitabilityInput = new QLineEdit("0.5");
    exploitabilityInput->setValidator(new QDoubleValidator(0.0, 100.0, 4, this));

    exploitIntervalInput = new QLineEdit("25");
    exploitIntervalInput->setValidator(new QIntValidator(1, 10000, this));

    threadsInput = new QLineEdit("8");
    threadsInput->setValidator(new QIntValidator(1, 256, this));

    algorithmCombo = new QComboBox;
    algorithmCombo->addItems({"CFR+", "DCFR", "PCFR+"});
    algorithmCombo->setToolTip("CFR+: classic regret matching+ • DCFR: discounted CFR • PCFR+: predictive CFR+");

    enableRbpCheck = new QCheckBox("Enable Regret-Based Pruning (RBP)");
    enableRbpCheck->setToolTip("Skips zero-probability subtrees after warmup iterations for faster solving.");

    solverLayout->addWidget(new QLabel("Max Iterations:"), 0, 0);
    solverLayout->addWidget(iterationsInput, 0, 1);
    solverLayout->addWidget(new QLabel("Target Exploitability (%):"), 0, 2);
    solverLayout->addWidget(exploitabilityInput, 0, 3);

    solverLayout->addWidget(new QLabel("Exploitability Interval:"), 1, 0);
    solverLayout->addWidget(exploitIntervalInput, 1, 1);
    solverLayout->addWidget(new QLabel("OpenMP Threads:"), 1, 2);
    solverLayout->addWidget(threadsInput, 1, 3);

    solverLayout->addWidget(new QLabel("Algorithm:"), 2, 0);
    solverLayout->addWidget(algorithmCombo, 2, 1);
    solverLayout->addWidget(enableRbpCheck, 2, 2, 1, 2);

    solverLayout->setColumnStretch(1, 1);
    solverLayout->setColumnStretch(3, 1);
    engineCardLayout->addLayout(solverLayout);
    cfgOuterLayout->addWidget(engineCard);

    mainLayout->addWidget(configContainer_);

    // Inline Validation Banner (hidden unless invalid input detected)
    validationBanner_ = new QFrame;
    validationBanner_->setObjectName("statusBanner");
    validationBanner_->setProperty("severity", "error");
    validationBanner_->setVisible(false);
    QHBoxLayout *valLayout = new QHBoxLayout(validationBanner_);
    valLayout->setContentsMargins(12, 8, 12, 8);
    validationLabel_ = new QLabel;
    validationLabel_->setWordWrap(true);
    validationLabel_->setStyleSheet("color: #FCA5A5; font-weight: 600;");
    valLayout->addWidget(validationLabel_);
    mainLayout->addWidget(validationBanner_);

    // Primary Execution & Result Actions
    QHBoxLayout *actionLayout = new QHBoxLayout;
    actionLayout->setSpacing(10);
    startSolvingButton = new QPushButton("Start Solving");
    stopSolvingButton = new QPushButton("Stop Solving");
    showResultButton = new QPushButton("Show Result");
    loadResultButton = new QPushButton("Load Result…");
    saveResultButton = new QPushButton("Save Result…");

    startSolvingButton->setProperty("variant", "primary");
    stopSolvingButton->setProperty("variant", "danger");
    showResultButton->setProperty("variant", "subtle");
    loadResultButton->setProperty("variant", "subtle");
    saveResultButton->setProperty("variant", "subtle");

    for (QPushButton *btn : {startSolvingButton, stopSolvingButton, showResultButton, loadResultButton, saveResultButton}) {
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        actionLayout->addWidget(btn);
    }
    mainLayout->addLayout(actionLayout);

    // Solving Progress Bar & Status Row
    QFrame *progressCard = new QFrame;
    progressCard->setObjectName("cardPanel");
    QVBoxLayout *progressLayout = new QVBoxLayout(progressCard);
    progressLayout->setContentsMargins(12, 8, 12, 8);
    progressLayout->setSpacing(6);

    QHBoxLayout *statusRow = new QHBoxLayout;
    solveStatusLabel = new QLabel("Idle — Ready to build tree or solve");
    solveStatusLabel->setStyleSheet("color: #D1D5DB; font-size: 12px; font-weight: 600;");
    statusRow->addWidget(solveStatusLabel, 1);
    progressLayout->addLayout(statusRow);

    solveProgressBar = new QProgressBar;
    solveProgressBar->setRange(0, 100);
    solveProgressBar->setValue(0);
    solveProgressBar->setFormat("%p% (%v / %m)");
    progressLayout->addWidget(solveProgressBar);
    mainLayout->addWidget(progressCard);

    // Log Area + Header/Clear button
    QHBoxLayout *logHeaderRow = new QHBoxLayout;
    QLabel *logTitle = new QLabel("SOLVER LOG");
    logTitle->setObjectName("sectionTitle");
    clearLogButton = new QPushButton("Clear Log");
    clearLogButton->setProperty("variant", "subtle");
    clearLogButton->setProperty("compact", true);
    logHeaderRow->addWidget(logTitle);
    logHeaderRow->addStretch();
    logHeaderRow->addWidget(clearLogButton);
    mainLayout->addLayout(logHeaderRow);

    logTextEdit = new QTextEdit(this);
    logTextEdit->setReadOnly(true);
    logTextEdit->setStyleSheet("font-family: monospace; font-size: 12px; color: #CBD5E1;");
    logTextEdit->setMinimumHeight(170);
    mainLayout->addWidget(logTextEdit);

    setMinimumSize(880, 720);
    resize(980, 920);

    // Signals
    connect(selectBoardButton, &QPushButton::clicked, this, &MainWindow::showBoardSelector);
    connect(selectIPButton, &QPushButton::clicked, this, &MainWindow::showIPRangeSelector);
    connect(selectOOPButton, &QPushButton::clicked, this, &MainWindow::showOOPRangeSelector);
    connect(copyRangeButton, &QPushButton::clicked, this, &MainWindow::copyRangeIPtoOOP);
    connect(swapRangesButton, &QPushButton::clicked, this, &MainWindow::swapRanges);
    connect(copySizesButton, &QPushButton::clicked, this, &MainWindow::copyIPtoOOP);

    connect(boardInput, &QLineEdit::textChanged, this, &MainWindow::updateBoardPreviewAndCombos);
    connect(potInput, &QLineEdit::textChanged, this, &MainWindow::updateSprDisplay);
    connect(effectiveStackInput, &QLineEdit::textChanged, this, &MainWindow::updateSprDisplay);

    connect(buildTreeButton, &QPushButton::clicked, this, &MainWindow::buildTree);
    connect(estimateMemoryButton, &QPushButton::clicked, this, &MainWindow::estimateMemory);
    connect(startSolvingButton, &QPushButton::clicked, this, &MainWindow::startSolving);
    connect(stopSolvingButton, &QPushButton::clicked, this, &MainWindow::stopSolving);
    connect(showResultButton, &QPushButton::clicked, this, &MainWindow::showResult);
    connect(loadResultButton, &QPushButton::clicked, this, &MainWindow::loadResult);
    connect(saveResultButton, &QPushButton::clicked, this, &MainWindow::saveResult);
    connect(clearLogButton, &QPushButton::clicked, this, &MainWindow::clearLog);
}

QWidget* MainWindow::createStreetControls(const QString& title, StreetControls& controls, bool includeDonk) {
    QFrame *widget = new QFrame;
    widget->setObjectName("streetControl");
    widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QVBoxLayout *layout = new QVBoxLayout(widget);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(8);

    QLabel *titleLabel = new QLabel(title);
    titleLabel->setObjectName("sectionTitle");
    layout->addWidget(titleLabel);

    auto addPercentRow = [&](const QString& labelText, QLineEdit*& edit, const QString& defaultVal, const QString& placeholder) {
        QLabel *lbl = new QLabel(labelText);
        lbl->setObjectName("mutedLabel");
        layout->addWidget(lbl);

        QHBoxLayout *row = new QHBoxLayout;
        row->setSpacing(6);
        edit = new QLineEdit(defaultVal);
        edit->setPlaceholderText(placeholder);
        edit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        QLabel *pctLbl = new QLabel("%");
        pctLbl->setObjectName("mutedLabel");
        row->addWidget(edit, 1);
        row->addWidget(pctLbl);
        layout->addLayout(row);
    };

    addPercentRow("Bet Sizes:", controls.betSizes, "50", "e.g. 33, 75, 125");
    addPercentRow("Raise Sizes:", controls.raiseSizes, "60", "e.g. 60, 100");

    if (includeDonk) {
        addPercentRow("Donk Sizes:", controls.donkSizes, "", "optional, e.g. 33");
    }

    controls.addAllIn = new QCheckBox("Add All-In");
    controls.addAllIn->setChecked(true);
    layout->addWidget(controls.addAllIn);

    return widget;
}

void MainWindow::markInvalid(QWidget* w, bool invalid) {
    if (!w) return;
    w->setProperty("invalid", invalid);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

void MainWindow::clearValidationErrors() {
    validationBanner_->setVisible(false);
    for (QWidget* w : std::vector<QWidget*>{
             boardInput, potInput, effectiveStackInput, raiseLimitInput,
             allinThresholdInput, iterationsInput, exploitabilityInput,
             exploitIntervalInput, threadsInput}) {
        markInvalid(w, false);
    }
}

void MainWindow::showValidationError(const QString& message) {
    validationLabel_->setText(message);
    validationBanner_->setVisible(true);
    appendToLog("[VALIDATION ERROR] " + message);
}

bool MainWindow::parseBoardCards(std::vector<int>& boardOut, QString& errorOut) const {
    boardOut.clear();
    QString boardText = boardInput->text().trimmed();
    if (boardText.isEmpty()) {
        return true; // 0 cards = Preflop
    }
    QStringList cardTokens = boardText.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    QSet<int> seen;
    for (const QString& tok : cardTokens) {
        auto val = poker_solver::core::Card::StringToInt(tok.toStdString());
        if (!val) {
            errorOut = QString("Invalid board card token: '%1' (expected e.g. '5d 9h 4s').").arg(tok);
            return false;
        }
        if (seen.contains(*val)) {
            errorOut = QString("Duplicate board card: '%1'.").arg(tok);
            return false;
        }
        seen.insert(*val);
        boardOut.push_back(*val);
    }
    size_t n = boardOut.size();
    if (n != 0 && n != 3 && n != 4 && n != 5) {
        errorOut = QString("Board must have 0 (Preflop), 3 (Flop), 4 (Turn), or 5 (River) cards; found %1.").arg(n);
        return false;
    }
    return true;
}

bool MainWindow::validateConfiguration(std::vector<int>& boardOut,
                                       std::vector<poker_solver::core::PrivateHand>& ipHandsOut,
                                       std::vector<poker_solver::core::PrivateHand>& oopHandsOut,
                                       QString& errorOut) {
    clearValidationErrors();

    if (!parseBoardCards(boardOut, errorOut)) {
        markInvalid(boardInput);
        return false;
    }

    auto parsePositiveDouble = [&](QLineEdit* edit, const QString& name, double& out) -> bool {
        bool ok = false;
        double v = edit->text().trimmed().toDouble(&ok);
        if (!ok || v <= 0.0) {
            markInvalid(edit);
            errorOut = QString("%1 must be a positive number.").arg(name);
            return false;
        }
        out = v;
        return true;
    };

    double pot = 0.0, stack = 0.0, allinThresh = 0.0;
    if (!parsePositiveDouble(potInput, "Initial Pot", pot)) return false;
    if (!parsePositiveDouble(effectiveStackInput, "Effective Stack", stack)) return false;

    bool okRaise = false;
    int raiseLimit = raiseLimitInput->text().trimmed().toInt(&okRaise);
    if (!okRaise || raiseLimit < 0) {
        markInvalid(raiseLimitInput);
        errorOut = "Raise Limit must be a non-negative integer.";
        return false;
    }

    bool okThresh = false;
    allinThresh = allinThresholdInput->text().trimmed().toDouble(&okThresh);
    if (!okThresh || allinThresh <= 0.0 || allinThresh > 1.0) {
        markInvalid(allinThresholdInput);
        errorOut = "All-In Threshold must be in (0.0, 1.0].";
        return false;
    }

    bool okIter = false;
    int iters = iterationsInput->text().trimmed().toInt(&okIter);
    if (!okIter || iters < 1) {
        markInvalid(iterationsInput);
        errorOut = "Max Iterations must be at least 1.";
        return false;
    }

    bool okExp = false;
    double targetExp = exploitabilityInput->text().trimmed().toDouble(&okExp);
    if (!okExp || targetExp < 0.0) {
        markInvalid(exploitabilityInput);
        errorOut = "Target Exploitability must be >= 0.";
        return false;
    }

    bool okInterval = false;
    int expInt = exploitIntervalInput->text().trimmed().toInt(&okInterval);
    if (!okInterval || expInt < 1) {
        markInvalid(exploitIntervalInput);
        errorOut = "Exploitability Interval must be at least 1.";
        return false;
    }

    bool okThreads = false;
    int threads = threadsInput->text().trimmed().toInt(&okThreads);
    if (!okThreads || threads < 1) {
        markInvalid(threadsInput);
        errorOut = "OpenMP Threads must be at least 1.";
        return false;
    }

    try {
        ipHandsOut = poker_solver::ranges::PrivateRangeConverter::StringToPrivateHands(
            ipRange_.toStdString(), boardOut);
    } catch (const std::exception& e) {
        errorOut = QString("IP Range invalid: %1").arg(e.what());
        return false;
    }

    try {
        oopHandsOut = poker_solver::ranges::PrivateRangeConverter::StringToPrivateHands(
            oopRange_.toStdString(), boardOut);
    } catch (const std::exception& e) {
        errorOut = QString("OOP Range invalid: %1").arg(e.what());
        return false;
    }

    if (ipHandsOut.empty() || oopHandsOut.empty()) {
        errorOut = "Both IP and OOP ranges must contain at least 1 live hand for the selected board.";
        return false;
    }

    return true;
}

void MainWindow::updateBoardPreviewAndCombos() {
    std::vector<int> board_ints;
    QString err;
    if (parseBoardCards(board_ints, err)) {
        markInvalid(boardInput, false);
        if (board_ints.empty()) {
            boardPreviewLabel->setText("<span style=\"color: #9CA3AF;\">Preflop</span>");
        } else {
            QString html;
            for (int c : board_ints) {
                html += StrategyExplorer::formatCardHtml(
                            QString::fromStdString(poker_solver::core::Card::IntToString(c))) + " ";
            }
            boardPreviewLabel->setText(html);
        }
    } else {
        boardPreviewLabel->setText("<span style=\"color: #FCA5A5;\">Invalid board</span>");
    }
    updateRangeButtonLabels();
}

void MainWindow::updateSprDisplay() {
    bool okPot = false, okStack = false;
    double pot = potInput->text().trimmed().toDouble(&okPot);
    double stack = effectiveStackInput->text().trimmed().toDouble(&okStack);
    if (okPot && okStack && pot > 0.0 && stack > 0.0) {
        sprLabel->setText(QString("SPR: %1").arg(stack / pot, 0, 'f', 2));
    } else {
        sprLabel->setText("SPR: —");
    }
}

void MainWindow::updateRangeButtonLabels() {
    std::vector<int> board_ints;
    QString boardErr;
    if (!parseBoardCards(board_ints, boardErr)) {
        board_ints.clear();
    }

    auto formatBtn = [&](QPushButton* btn, const QString& role, const QString& rangeStr) {
        try {
            auto hands = poker_solver::ranges::PrivateRangeConverter::StringToPrivateHands(
                rangeStr.toStdString(), board_ints);
            double weighted = 0.0;
            for (const auto& h : hands) weighted += h.weight();
            double pct = (weighted / 1326.0) * 100.0;
            btn->setText(QString("%1 Range — %2 combos (%3%)")
                             .arg(role)
                             .arg(weighted, 0, 'f', 1)
                             .arg(pct, 0, 'f', 1));
        } catch (const std::exception&) {
            btn->setText(QString("%1 Range — Invalid Syntax").arg(role));
        }
    };

    formatBtn(selectIPButton, "IP", ipRange_);
    formatBtn(selectOOPButton, "OOP", oopRange_);
}

void MainWindow::onSpotPresetChanged(int index) {
    if (index <= 0) return;

    if (index == 1) { // SRP 100bb
        potInput->setText("50");
        effectiveStackInput->setText("200");
        flopIP.betSizes->setText("33, 75");
        flopIP.raiseSizes->setText("60");
        turnIP.betSizes->setText("50, 100");
        turnIP.raiseSizes->setText("60");
        riverIP.betSizes->setText("75");
        riverIP.raiseSizes->setText("60");
    } else if (index == 2) { // 3-Bet Pot 100bb
        potInput->setText("120");
        effectiveStackInput->setText("170");
        flopIP.betSizes->setText("33, 67");
        flopIP.raiseSizes->setText("50");
        turnIP.betSizes->setText("50");
        turnIP.raiseSizes->setText("50");
        riverIP.betSizes->setText("67");
        riverIP.raiseSizes->setText("50");
    } else if (index == 3) { // 4-Bet Pot 100bb
        potInput->setText("240");
        effectiveStackInput->setText("110");
        flopIP.betSizes->setText("25, 50");
        flopIP.raiseSizes->setText("50");
        turnIP.betSizes->setText("50");
        turnIP.raiseSizes->setText("50");
        riverIP.betSizes->setText("50");
        riverIP.raiseSizes->setText("50");
    } else if (index == 4) { // Short Stack
        potInput->setText("40");
        effectiveStackInput->setText("60");
        flopIP.betSizes->setText("33, 75");
        flopIP.raiseSizes->setText("60");
        turnIP.betSizes->setText("50");
        turnIP.raiseSizes->setText("60");
        riverIP.betSizes->setText("50");
        riverIP.raiseSizes->setText("60");
    }
    copyIPtoOOP();
    updateSprDisplay();
}

void MainWindow::showBoardSelector() {
    BoardSelector selector(this, boardInput->text());
    if (selector.exec() == QDialog::Accepted) {
        boardInput->setText(selector.getSelectedBoard());
    }
}

void MainWindow::showIPRangeSelector() {
    std::vector<int> board_ints;
    QString err;
    parseBoardCards(board_ints, err);

    RangeSelector selector(this, true, board_ints);
    selector.setSelectedRange(ipRange_);
    if (selector.exec() == QDialog::Accepted) {
        ipRange_ = selector.getSelectedRange();
        updateRangeButtonLabels();
        appendToLog(QString("Updated IP range: %1").arg(ipRange_));
    }
}

void MainWindow::showOOPRangeSelector() {
    std::vector<int> board_ints;
    QString err;
    parseBoardCards(board_ints, err);

    RangeSelector selector(this, false, board_ints);
    selector.setSelectedRange(oopRange_);
    if (selector.exec() == QDialog::Accepted) {
        oopRange_ = selector.getSelectedRange();
        updateRangeButtonLabels();
        appendToLog(QString("Updated OOP range: %1").arg(oopRange_));
    }
}

void MainWindow::copyRangeIPtoOOP() {
    oopRange_ = ipRange_;
    updateRangeButtonLabels();
    appendToLog("Copied IP range to OOP range.");
}

void MainWindow::swapRanges() {
    std::swap(ipRange_, oopRange_);
    updateRangeButtonLabels();
    appendToLog("Swapped IP and OOP ranges.");
}

void MainWindow::copyIPtoOOP() {
    flopOOP.betSizes->setText(flopIP.betSizes->text());
    flopOOP.raiseSizes->setText(flopIP.raiseSizes->text());
    flopOOP.addAllIn->setChecked(flopIP.addAllIn->isChecked());

    turnOOP.betSizes->setText(turnIP.betSizes->text());
    turnOOP.raiseSizes->setText(turnIP.raiseSizes->text());
    turnOOP.addAllIn->setChecked(turnIP.addAllIn->isChecked());

    riverOOP.betSizes->setText(riverIP.betSizes->text());
    riverOOP.raiseSizes->setText(riverIP.raiseSizes->text());
    riverOOP.addAllIn->setChecked(riverIP.addAllIn->isChecked());

    appendToLog("Copied IP street bet/raise sizes and all-in flags to OOP (ranges unchanged).");
}

poker_solver::config::Rule MainWindow::buildRuleFromUI(const std::vector<int>& initial_board_ints) const {
    poker_solver::core::Deck deck;

    double pot = potInput->text().trimmed().toDouble();
    double initial_oop_commit = pot / 2.0;
    double initial_ip_commit = pot / 2.0;
    double effective_stack = effectiveStackInput->text().trimmed().toDouble();
    int raise_limit = raiseLimitInput->text().trimmed().toInt();
    double all_in_threshold = allinThresholdInput->text().trimmed().toDouble();

    poker_solver::core::GameRound starting_round = poker_solver::core::GameRound::kFlop;
    if (initial_board_ints.empty()) {
        starting_round = poker_solver::core::GameRound::kPreflop;
    } else if (initial_board_ints.size() == 3) {
        starting_round = poker_solver::core::GameRound::kFlop;
    } else if (initial_board_ints.size() == 4) {
        starting_round = poker_solver::core::GameRound::kTurn;
    } else if (initial_board_ints.size() == 5) {
        starting_round = poker_solver::core::GameRound::kRiver;
    }

    auto parseSizes = [](QLineEdit* edit) -> std::vector<double> {
        std::vector<double> sizes;
        if (!edit) return sizes;
        QString text = edit->text().trimmed();
        QStringList tokens = text.split(QRegularExpression("[,\\s]+"), Qt::SkipEmptyParts);
        for (const QString& tok : tokens) {
            bool ok = false;
            double val = tok.toDouble(&ok);
            if (ok && val > 0.0) {
                sizes.push_back(val);
            }
        }
        return sizes;
    };

    poker_solver::config::StreetSetting flop_ip(parseSizes(flopIP.betSizes), parseSizes(flopIP.raiseSizes), {}, flopIP.addAllIn->isChecked());
    poker_solver::config::StreetSetting flop_oop(parseSizes(flopOOP.betSizes), parseSizes(flopOOP.raiseSizes), {}, flopOOP.addAllIn->isChecked());
    poker_solver::config::StreetSetting turn_ip(parseSizes(turnIP.betSizes), parseSizes(turnIP.raiseSizes), {}, turnIP.addAllIn->isChecked());
    poker_solver::config::StreetSetting turn_oop(parseSizes(turnOOP.betSizes), parseSizes(turnOOP.raiseSizes), parseSizes(turnOOP.donkSizes), turnOOP.addAllIn->isChecked());
    poker_solver::config::StreetSetting river_ip(parseSizes(riverIP.betSizes), parseSizes(riverIP.raiseSizes), {}, riverIP.addAllIn->isChecked());
    poker_solver::config::StreetSetting river_oop(parseSizes(riverOOP.betSizes), parseSizes(riverOOP.raiseSizes), parseSizes(riverOOP.donkSizes), riverOOP.addAllIn->isChecked());

    poker_solver::config::StreetSetting preflop_ip = (starting_round == poker_solver::core::GameRound::kPreflop)
                                                         ? flop_ip
                                                         : poker_solver::config::StreetSetting();
    poker_solver::config::StreetSetting preflop_oop = (starting_round == poker_solver::core::GameRound::kPreflop)
                                                          ? flop_oop
                                                          : poker_solver::config::StreetSetting();

    poker_solver::config::GameTreeBuildingSettings settings(
        flop_ip, turn_ip, river_ip,
        flop_oop, turn_oop, river_oop,
        preflop_ip, preflop_oop
    );

    return poker_solver::config::Rule(
        deck,
        initial_oop_commit,
        initial_ip_commit,
        starting_round,
        initial_board_ints,
        raise_limit,
        1.0, 2.0,
        effective_stack,
        settings,
        all_in_threshold
    );
}

QString MainWindow::findDictionaryPath() const {
    QString appDir = QCoreApplication::applicationDirPath();
    if (QFile::exists(appDir + "/five_card_strength.txt") || QFile::exists(appDir + "/five_card_strength.bin")) {
        return appDir + "/five_card_strength.txt";
    }
    if (QFile::exists("test_data/five_card_strength.txt")) {
        return "test_data/five_card_strength.txt";
    }
    if (QFile::exists("build/five_card_strength.txt")) {
        return "build/five_card_strength.txt";
    }
    return "five_card_strength.txt";
}

void MainWindow::buildTree() {
    std::vector<int> board_ints;
    std::vector<poker_solver::core::PrivateHand> ip_hands, oop_hands;
    QString err;
    if (!validateConfiguration(board_ints, ip_hands, oop_hands, err)) {
        showValidationError(err);
        return;
    }

    appendToLog("Building game tree from user configuration...");
    try {
        auto rule = buildRuleFromUI(board_ints);
        poker_solver::tree::GameTree tree(rule);
        appendToLog(QString("Game tree built successfully: %1 action nodes, %2 chance nodes, %3 terminal nodes, %4 showdown nodes.")
                        .arg(tree.GetNumActionNodes())
                        .arg(tree.GetNumChanceNodes())
                        .arg(tree.GetNumTerminalNodes())
                        .arg(tree.GetNumShowdownNodes()));
    } catch (const std::exception& e) {
        appendToLog(QString("[ERROR] Failed to build tree: %1").arg(e.what()));
    }
}

void MainWindow::estimateMemory() {
    std::vector<int> board_ints;
    std::vector<poker_solver::core::PrivateHand> ip_hands, oop_hands;
    QString err;
    if (!validateConfiguration(board_ints, ip_hands, oop_hands, err)) {
        showValidationError(err);
        return;
    }

    appendToLog("Estimating trainable memory requirements...");
    try {
        auto rule = buildRuleFromUI(board_ints);
        poker_solver::tree::GameTree tree(rule);

        uint64_t bytes = tree.EstimateTrainableMemory(ip_hands.size(), oop_hands.size());
        double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
        appendToLog(QString("Estimated trainable memory: %1 MB (%2 bytes) for %3 IP combos and %4 OOP combos.")
                        .arg(mb, 0, 'f', 2)
                        .arg(bytes)
                        .arg(ip_hands.size())
                        .arg(oop_hands.size()));
    } catch (const std::exception& e) {
        appendToLog(QString("[ERROR] Failed to estimate memory: %1").arg(e.what()));
    }
}

void MainWindow::setSolvingState(bool running) {
    isSolving_ = running;
    if (configContainer_) {
        configContainer_->setEnabled(!running);
    }
    if (running) {
        solveElapsedTimer_.start();
        elapsedTickTimer_->start();
    } else {
        elapsedTickTimer_->stop();
    }
    updateActionButtonsState();
}

void MainWindow::updateActionButtonsState() {
    bool hasStrategy = (lastStrategy_ != nullptr && !lastStrategy_->is_null());
    startSolvingButton->setEnabled(!isSolving_ && !ioBusy_);
    stopSolvingButton->setEnabled(isSolving_);
    loadResultButton->setEnabled(!isSolving_ && !ioBusy_);
    saveResultButton->setEnabled(!isSolving_ && !ioBusy_ && hasStrategy);
    showResultButton->setEnabled(!isSolving_ && !ioBusy_ && hasStrategy);
}

void MainWindow::startSolving() {
    if (isSolving_ || ioBusy_) return;

    std::vector<int> board_ints;
    std::vector<poker_solver::core::PrivateHand> ip_hands, oop_hands;
    QString err;
    if (!validateConfiguration(board_ints, ip_hands, oop_hands, err)) {
        showValidationError(err);
        return;
    }

    try {
        auto rule = buildRuleFromUI(board_ints);
        uint64_t initial_board_mask = poker_solver::core::Card::CardIntsToUint64(board_ints);

        poker_solver::solver::CfrPlusSolver::Config config;
        config.iteration_limit = iterationsInput->text().trimmed().toInt();
        config.num_threads = threadsInput->text().trimmed().toInt();
        config.target_exploitability = exploitabilityInput->text().trimmed().toDouble();
        config.exploitability_interval = exploitIntervalInput->text().trimmed().toInt();
        config.enable_rbp = enableRbpCheck->isChecked();

        int algIdx = algorithmCombo->currentIndex();
        if (algIdx == 1) {
            config.algorithm = poker_solver::solver::SolverAlgorithm::kDcfr;
            config.use_dcfr = true;
        } else if (algIdx == 2) {
            config.algorithm = poker_solver::solver::SolverAlgorithm::kPcfrPlus;
            config.use_dcfr = false;
        } else {
            config.algorithm = poker_solver::solver::SolverAlgorithm::kCfrPlus;
            config.use_dcfr = false;
        }

        plannedIterations_ = config.iteration_limit;
        currentIteration_ = 0;
        latestExploitability_ = -1.0;

        solveProgressBar->setRange(0, plannedIterations_);
        solveProgressBar->setValue(0);
        solveStatusLabel->setText("Preparing solver on background thread...");

        QPointer<MainWindow> self(this);
        config.progress_callback = [self](int iter) {
            if (!self) return;
            QMetaObject::invokeMethod(self.data(), [self, iter]() {
                if (self) self->onSolverProgress(iter);
            }, Qt::QueuedConnection);
        };
        config.exploitability_callback = [self](int iter, double exp) {
            if (!self) return;
            QMetaObject::invokeMethod(self.data(), [self, iter, exp]() {
                if (self) self->onSolverExploitability(iter, exp);
            }, Qt::QueuedConnection);
        };

        appendToLog(QString("Starting %1 solve | Board: %2 | Pot: %3 | Stack: %4 | IP: %5 | OOP: %6 | Threads: %7 | RBP: %8")
                        .arg(algorithmCombo->currentText())
                        .arg(boardInput->text().trimmed().isEmpty() ? "Preflop" : boardInput->text().trimmed())
                        .arg(rule.initial_pot())
                        .arg(rule.initial_effective_stack())
                        .arg(ip_hands.size())
                        .arg(oop_hands.size())
                        .arg(config.num_threads)
                        .arg(config.enable_rbp ? "ON" : "OFF"));

        setSolvingState(true);

        SolverJobParams params(
            std::move(rule),
            std::move(ip_hands),
            std::move(oop_hands),
            initial_board_mask,
            findDictionaryPath().toStdString(),
            std::move(config)
        );

        solverThread_ = new QThread(this);
        solverThread_->setStackSize(8 * 1024 * 1024);
        solverWorker_ = new SolverWorker(std::move(params));
        solverWorker_->moveToThread(solverThread_);

        connect(solverThread_, &QThread::started, solverWorker_, &SolverWorker::process);
        connect(solverWorker_, &SolverWorker::statusMessage, this, &MainWindow::onSolverStatus);
        connect(solverWorker_, &SolverWorker::finishedStrategy, this, &MainWindow::onSolverFinishedStrategy);
        connect(solverWorker_, &SolverWorker::cancelled, this, &MainWindow::onSolverCancelled);
        connect(solverWorker_, &SolverWorker::error, this, &MainWindow::onSolverError);

        connect(solverWorker_, &SolverWorker::finishedStrategy, solverThread_, &QThread::quit);
        connect(solverWorker_, &SolverWorker::cancelled, solverThread_, &QThread::quit);
        connect(solverWorker_, &SolverWorker::error, solverThread_, &QThread::quit);

        connect(solverThread_, &QThread::finished, solverWorker_, &QObject::deleteLater);
        connect(solverThread_, &QThread::finished, solverThread_, &QObject::deleteLater);

        solverThread_->start();
    } catch (const std::exception& e) {
        appendToLog(QString("[ERROR] Failed to launch solver: %1").arg(e.what()));
        setSolvingState(false);
    }
}

void MainWindow::stopSolving() {
    if (solverWorker_) {
        appendToLog("Stop requested — finishing current iteration gracefully...");
        solveStatusLabel->setText("Stopping after current iteration...");
        stopSolvingButton->setEnabled(false);
        solverWorker_->requestStop();
    }
}

void MainWindow::onSolverStatus(const QString& message) {
    appendToLog(message);
    if (currentIteration_ == 0) {
        solveStatusLabel->setText(message);
    }
}

void MainWindow::onSolverProgress(int iteration) {
    currentIteration_ = iteration;
    solveProgressBar->setValue(std::min(iteration, plannedIterations_));
    onElapsedTimerTick();
}

void MainWindow::onSolverExploitability(int iteration, double exploitability) {
    currentIteration_ = iteration;
    latestExploitability_ = exploitability;
    solveProgressBar->setValue(std::min(iteration, plannedIterations_));
    appendToLog(QString("Iteration %1 — Exploitability: %2%").arg(iteration).arg(exploitability, 0, 'f', 4));
    onElapsedTimerTick();
}

void MainWindow::onElapsedTimerTick() {
    if (!isSolving_) return;
    QString status = QString("Solving: Iteration %1 / %2").arg(currentIteration_).arg(plannedIterations_);
    if (latestExploitability_ >= 0.0) {
        status += QString("  |  Exploitability: %1%").arg(latestExploitability_, 0, 'f', 4);
    }
    status += QString("  |  Elapsed: %1").arg(formatDurationMs(solveElapsedTimer_.elapsed()));
    solveStatusLabel->setText(status);
}

void MainWindow::onSolverFinishedStrategy(const std::shared_ptr<const nlohmann::json>& strategy_ptr) {
    qint64 elapsed = solveElapsedTimer_.elapsed();
    lastStrategy_ = strategy_ptr;
    setSolvingState(false);
    solveProgressBar->setValue(plannedIterations_);

    QString summary = QString("Complete in %1").arg(formatDurationMs(elapsed));
    if (latestExploitability_ >= 0.0) {
        summary += QString("  |  Final Exploitability: %1%").arg(latestExploitability_, 0, 'f', 4);
    }
    solveStatusLabel->setText(summary);
    appendToLog("Solving complete! Strategy is ready. Click 'Show Result' to inspect.");
}

void MainWindow::onSolverCancelled() {
    setSolvingState(false);
    solveStatusLabel->setText("Cancelled by user");
    appendToLog("Solver stopped before training completed.");
}

void MainWindow::onSolverError(const QString& err) {
    setSolvingState(false);
    solveStatusLabel->setText("Error: " + err);
    appendToLog("[ERROR] Solver failed: " + err);
}

void MainWindow::showResult() {
    if (!lastStrategy_ || lastStrategy_->is_null()) {
        appendToLog("No strategy available. Run the solver or load a JSON result first.");
        return;
    }
    auto *explorer = new StrategyExplorer(lastStrategy_, nullptr);
    explorer->setAttribute(Qt::WA_DeleteOnClose);
    explorer->show();
    explorer->raise();
    explorer->activateWindow();
}

void MainWindow::loadResult() {
    if (isSolving_ || ioBusy_) return;

    QString fileName = QFileDialog::getOpenFileName(this, "Open Strategy JSON", "", "JSON Files (*.json)");
    if (fileName.isEmpty()) return;

    ioBusy_ = true;
    updateActionButtonsState();
    solveStatusLabel->setText("Loading JSON file in background...");
    appendToLog("Loading strategy JSON: " + fileName);

    ioThread_ = new QThread(this);
    ioWorker_ = new JsonFileWorker;
    ioWorker_->moveToThread(ioThread_);

    connect(ioThread_, &QThread::started, ioWorker_, [w = ioWorker_, fileName]() {
        w->loadFile(fileName);
    });
    connect(ioWorker_, &JsonFileWorker::loaded, this, &MainWindow::onJsonLoaded);
    connect(ioWorker_, &JsonFileWorker::failed, this, &MainWindow::onJsonIoFailed);

    connect(ioWorker_, &JsonFileWorker::loaded, ioThread_, &QThread::quit);
    connect(ioWorker_, &JsonFileWorker::failed, ioThread_, &QThread::quit);
    connect(ioThread_, &QThread::finished, ioWorker_, &QObject::deleteLater);
    connect(ioThread_, &QThread::finished, ioThread_, &QObject::deleteLater);

    ioThread_->start();
}

void MainWindow::saveResult() {
    if (isSolving_ || ioBusy_ || !lastStrategy_ || lastStrategy_->is_null()) return;

    QString fileName = QFileDialog::getSaveFileName(this, "Save Strategy JSON", "strategy_output.json", "JSON Files (*.json)");
    if (fileName.isEmpty()) return;

    ioBusy_ = true;
    updateActionButtonsState();
    solveStatusLabel->setText("Saving strategy JSON in background...");
    appendToLog("Saving strategy JSON: " + fileName);

    ioThread_ = new QThread(this);
    ioWorker_ = new JsonFileWorker;
    ioWorker_->moveToThread(ioThread_);

    auto dataCopy = lastStrategy_;
    connect(ioThread_, &QThread::started, ioWorker_, [w = ioWorker_, fileName, dataCopy]() {
        w->saveFile(fileName, dataCopy);
    });
    connect(ioWorker_, &JsonFileWorker::saved, this, &MainWindow::onJsonSaved);
    connect(ioWorker_, &JsonFileWorker::failed, this, &MainWindow::onJsonIoFailed);

    connect(ioWorker_, &JsonFileWorker::saved, ioThread_, &QThread::quit);
    connect(ioWorker_, &JsonFileWorker::failed, ioThread_, &QThread::quit);
    connect(ioThread_, &QThread::finished, ioWorker_, &QObject::deleteLater);
    connect(ioThread_, &QThread::finished, ioThread_, &QObject::deleteLater);

    ioThread_->start();
}

void MainWindow::onJsonLoaded(const QString& filePath, const std::shared_ptr<const nlohmann::json>& data) {
    ioBusy_ = false;
    lastStrategy_ = data;
    updateActionButtonsState();
    solveStatusLabel->setText("Loaded strategy from " + filePath);
    appendToLog("Successfully loaded strategy from " + filePath);
    showResult();
}

void MainWindow::onJsonSaved(const QString& filePath) {
    ioBusy_ = false;
    updateActionButtonsState();
    solveStatusLabel->setText("Saved strategy to " + filePath);
    appendToLog("Successfully saved strategy to " + filePath);
}

void MainWindow::onJsonIoFailed(const QString& err) {
    ioBusy_ = false;
    updateActionButtonsState();
    solveStatusLabel->setText("File I/O error");
    appendToLog("[ERROR] " + err);
}

void MainWindow::appendToLog(const QString& text) {
    logTextEdit->append(text);
}

void MainWindow::clearLog() {
    logTextEdit->clear();
}
