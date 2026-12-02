#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QElapsedTimer>
#include <QMainWindow>
#include <QPointer>
#include <QThread>
#include <memory>
#include <nlohmann/json.hpp>
#include <vector>

#include "solver_background_worker.h"

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTextEdit;
class QTimer;
class QWidget;

struct StreetControls {
    QLineEdit *betSizes = nullptr;
    QLineEdit *raiseSizes = nullptr;
    QLineEdit *donkSizes = nullptr;
    QCheckBox *addAllIn = nullptr;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void showBoardSelector();
    void showIPRangeSelector();
    void showOOPRangeSelector();
    void copyRangeIPtoOOP();
    void swapRanges();
    void copyIPtoOOP();
    void onSpotPresetChanged(int index);
    void updateBoardPreviewAndCombos();
    void updateSprDisplay();
    void buildTree();
    void estimateMemory();
    void startSolving();
    void stopSolving();
    void showResult();
    void loadResult();
    void saveResult();
    void clearLog();
    void appendToLog(const QString& text);

    // Callbacks from background workers
    void onSolverStatus(const QString& message);
    void onSolverProgress(int iteration);
    void onSolverExploitability(int iteration, double exploitability);
    void onSolverFinishedStrategy(const std::shared_ptr<const nlohmann::json>& strategy_ptr);
    void onSolverCancelled();
    void onSolverError(const QString& err);
    void onElapsedTimerTick();

    void onJsonLoaded(const QString& filePath, const std::shared_ptr<const nlohmann::json>& data);
    void onJsonSaved(const QString& filePath);
    void onJsonIoFailed(const QString& err);

private:
    void setupUI();
    QWidget* createStreetControls(const QString& title, StreetControls& controls, bool includeDonk = false);
    void updateRangeButtonLabels();
    void updateActionButtonsState();
    void setSolvingState(bool running);
    void showValidationError(const QString& message);
    void clearValidationErrors();
    void markInvalid(QWidget* w, bool invalid = true);
    bool parseBoardCards(std::vector<int>& boardOut, QString& errorOut) const;
    bool validateConfiguration(std::vector<int>& boardOut,
                               std::vector<poker_solver::core::PrivateHand>& ipHandsOut,
                               std::vector<poker_solver::core::PrivateHand>& oopHandsOut,
                               QString& errorOut);
    poker_solver::config::Rule buildRuleFromUI(const std::vector<int>& initial_board_ints) const;
    QString findDictionaryPath() const;

    QPointer<QThread> solverThread_;
    QPointer<SolverWorker> solverWorker_;
    QPointer<QThread> ioThread_;
    QPointer<JsonFileWorker> ioWorker_;

    std::shared_ptr<const nlohmann::json> lastStrategy_;
    QString ipRange_;
    QString oopRange_;

    bool isSolving_ = false;
    bool ioBusy_ = false;
    int plannedIterations_ = 200;
    int currentIteration_ = 0;
    double latestExploitability_ = -1.0;
    QElapsedTimer solveElapsedTimer_;
    QTimer *elapsedTickTimer_ = nullptr;

    // Header & Containers
    QWidget *configContainer_ = nullptr;
    QComboBox *spotPresetCombo = nullptr;
    QFrame *validationBanner_ = nullptr;
    QLabel *validationLabel_ = nullptr;

    // Range Selection
    QPushButton *selectIPButton = nullptr;
    QPushButton *selectOOPButton = nullptr;
    QPushButton *copyRangeButton = nullptr;
    QPushButton *swapRangesButton = nullptr;

    // Board Input
    QLineEdit *boardInput = nullptr;
    QLabel *boardPreviewLabel = nullptr;
    QPushButton *selectBoardButton = nullptr;

    // Street Controls
    StreetControls flopIP;
    StreetControls turnIP;
    StreetControls riverIP;
    StreetControls flopOOP;
    StreetControls turnOOP;
    StreetControls riverOOP;

    // Solver Configuration
    QLineEdit *raiseLimitInput = nullptr;
    QLineEdit *potInput = nullptr;
    QLineEdit *effectiveStackInput = nullptr;
    QLabel *sprLabel = nullptr;
    QLineEdit *allinThresholdInput = nullptr;
    QComboBox *algorithmCombo = nullptr;
    QCheckBox *enableRbpCheck = nullptr;

    // Solver Parameters
    QLineEdit *iterationsInput = nullptr;
    QLineEdit *exploitabilityInput = nullptr;
    QLineEdit *exploitIntervalInput = nullptr;
    QLineEdit *threadsInput = nullptr;

    // Action Buttons
    QPushButton *buildTreeButton = nullptr;
    QPushButton *estimateMemoryButton = nullptr;
    QPushButton *startSolvingButton = nullptr;
    QPushButton *stopSolvingButton = nullptr;
    QPushButton *showResultButton = nullptr;
    QPushButton *loadResultButton = nullptr;
    QPushButton *saveResultButton = nullptr;
    QPushButton *clearLogButton = nullptr;

    // Progress & Log
    QProgressBar *solveProgressBar = nullptr;
    QLabel *solveStatusLabel = nullptr;
    QTextEdit *logTextEdit = nullptr;
};

#endif // MAINWINDOW_H
