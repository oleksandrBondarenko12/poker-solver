#ifndef SOLVERWORKER_H
#define SOLVERWORKER_H

#include <QMetaType>
#include <QObject>
#include <QString>
#include <atomic>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "poker_solver/core/poker_card.h"
#include "poker_solver/evaluator/table_hand_evaluator.h"
#include "poker_solver/ranges/range_distribution_manager.h"
#include "poker_solver/ranges/river_evaluation_cache.h"
#include "poker_solver/solver/public_chance_cfr_solver.h"
#include "poker_solver/tree/extensive_game_tree.h"
#include "poker_solver/tree/scenario_game_rule.h"

Q_DECLARE_METATYPE(std::shared_ptr<const nlohmann::json>)

struct SolverJobParams {
    poker_solver::config::Rule rule;
    std::vector<poker_solver::core::PrivateHand> ip_hands;
    std::vector<poker_solver::core::PrivateHand> oop_hands;
    uint64_t initial_board_mask;
    std::string dict_path;
    poker_solver::solver::CfrPlusSolver::Config solver_config;

    SolverJobParams(poker_solver::config::Rule rule_in,
                    std::vector<poker_solver::core::PrivateHand> ip_in,
                    std::vector<poker_solver::core::PrivateHand> oop_in,
                    uint64_t board_mask_in,
                    std::string dict_path_in,
                    poker_solver::solver::CfrPlusSolver::Config cfg_in)
        : rule(std::move(rule_in)),
          ip_hands(std::move(ip_in)),
          oop_hands(std::move(oop_in)),
          initial_board_mask(board_mask_in),
          dict_path(std::move(dict_path_in)),
          solver_config(std::move(cfg_in)) {}
};

class SolverWorker : public QObject {
    Q_OBJECT

public:
    explicit SolverWorker(SolverJobParams params, QObject *parent = nullptr)
        : QObject(parent), params_(std::move(params)) {}

    // Thread-safe stop request that can be called directly from the UI thread
    // even while process() blocks the worker thread's event loop.
    void requestStop() {
        stop_requested_.store(true, std::memory_order_release);
        std::lock_guard<std::mutex> lock(solver_mutex_);
        if (solver_) {
            solver_->Stop();
        }
    }

public slots:
    void process() {
        try {
            if (stop_requested_.load(std::memory_order_acquire)) {
                emit cancelled();
                return;
            }

            emit statusMessage("Loading hand strength evaluator...");
            auto evaluator = std::make_shared<poker_solver::eval::TableHandEvaluator>(params_.dict_path);
            if (stop_requested_.load(std::memory_order_acquire)) {
                emit cancelled();
                return;
            }

            emit statusMessage("Building game tree and range distributions...");
            auto phm = std::make_shared<poker_solver::ranges::PrivateHandManager>(
                std::vector<std::vector<poker_solver::core::PrivateHand>>{
                    params_.ip_hands, params_.oop_hands},
                params_.initial_board_mask);
            auto rrm = std::make_shared<poker_solver::ranges::RiverRangeManager>(evaluator);
            auto game_tree = std::make_shared<poker_solver::tree::GameTree>(params_.rule);

            if (stop_requested_.load(std::memory_order_acquire)) {
                emit cancelled();
                return;
            }

            uint64_t est_bytes = game_tree->EstimateTrainableMemory(
                params_.ip_hands.size(), params_.oop_hands.size());
            double est_mb = static_cast<double>(est_bytes) / (1024.0 * 1024.0);
            emit statusMessage(
                QString("Tree ready: %1 action nodes, %2 chance nodes (~%3 MB). Solving...")
                    .arg(game_tree->GetNumActionNodes())
                    .arg(game_tree->GetNumChanceNodes())
                    .arg(est_mb, 0, 'f', 2));

            std::shared_ptr<poker_solver::solver::CfrPlusSolver> local_solver;
            {
                std::lock_guard<std::mutex> lock(solver_mutex_);
                if (stop_requested_.load(std::memory_order_acquire)) {
                    emit cancelled();
                    return;
                }
                solver_ = std::make_shared<poker_solver::solver::CfrPlusSolver>(
                    game_tree, phm, rrm, params_.rule, params_.solver_config);
                local_solver = solver_;
            }

            local_solver->Train();

            if (stop_requested_.load(std::memory_order_acquire) &&
                local_solver->get_completed_iterations() <= 0) {
                emit cancelled();
                return;
            }

            emit statusMessage("Dumping strategy JSON for explorer...");
            auto json_ptr = std::make_shared<const nlohmann::json>(
                local_solver->DumpStrategy(true, -1, 13));
            emit finishedStrategy(json_ptr);
        } catch (const std::exception& e) {
            emit error(QString::fromStdString(e.what()));
        }
    }

signals:
    void statusMessage(const QString& message);
    void finishedStrategy(const std::shared_ptr<const nlohmann::json>& strategy_ptr);
    void cancelled();
    void error(const QString& err);

private:
    SolverJobParams params_;
    std::mutex solver_mutex_;
    std::shared_ptr<poker_solver::solver::CfrPlusSolver> solver_;
    std::atomic<bool> stop_requested_{false};
};

class JsonFileWorker : public QObject {
    Q_OBJECT

public:
    explicit JsonFileWorker(QObject *parent = nullptr) : QObject(parent) {}

public slots:
    void loadFile(const QString& filePath) {
        try {
            std::ifstream in(filePath.toStdString());
            if (!in.is_open()) {
                emit failed(QString("Failed to open file: %1").arg(filePath));
                return;
            }
            auto data = std::make_shared<nlohmann::json>();
            in >> *data;
            emit loaded(filePath, std::const_pointer_cast<const nlohmann::json>(data));
        } catch (const std::exception& e) {
            emit failed(QString("Failed to parse JSON: %1").arg(e.what()));
        }
    }

    void saveFile(const QString& filePath, const std::shared_ptr<const nlohmann::json>& data) {
        try {
            if (!data || data->is_null()) {
                emit failed("No strategy data available to save.");
                return;
            }
            std::ofstream out(filePath.toStdString());
            if (!out.is_open()) {
                emit failed(QString("Failed to open file for writing: %1").arg(filePath));
                return;
            }
            out << data->dump();
            if (!out.good()) {
                emit failed(QString("Write error while saving to: %1").arg(filePath));
                return;
            }
            emit saved(filePath);
        } catch (const std::exception& e) {
            emit failed(QString("Failed to save JSON: %1").arg(e.what()));
        }
    }

signals:
    void loaded(const QString& filePath, const std::shared_ptr<const nlohmann::json>& data);
    void saved(const QString& filePath);
    void failed(const QString& err);
};

#endif // SOLVERWORKER_H
