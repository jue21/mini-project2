#pragma once
#include "search_types.hpp"
#include "game_history.hpp"
#include <vector>
#include <unordered_map>

/* Killer moves: track up to 2 non-capture moves that caused cutoffs at each depth */
struct KillerMoves {
    static constexpr int MAX_DEPTH = 128;
    static constexpr int KILLERS_PER_DEPTH = 2;
    Move killers[MAX_DEPTH][KILLERS_PER_DEPTH] = {};
    
    void add_killer(int depth, const Move& m){
        if(depth >= MAX_DEPTH) return;
        if(m == killers[depth][0]) return; // already first killer
        killers[depth][1] = killers[depth][0];
        killers[depth][0] = m;
    }
    
    bool is_killer(int depth, const Move& m) const {
        if(depth >= MAX_DEPTH) return false;
        return m == killers[depth][0] || m == killers[depth][1];
    }
};

/* Transposition table entry for caching position evaluations */
struct TranspositionEntry {
    uint64_t hash = 0;
    int depth = 0;
    int score = 0;
    int flag = 0;  // 0=exact, 1=lower bound (alpha cutoff), 2=upper bound (beta cutoff)
};

/* Simple transposition table using Zobrist hashing */
class TranspositionTable {
public:
    static constexpr size_t TT_SIZE = 1024 * 1024;  // 1M entries * ~24 bytes = ~24MB
    
    TranspositionTable() {
        entries.resize(TT_SIZE);
    }
    
    void store(uint64_t hash, int depth, int score, int flag) {
        size_t idx = hash % TT_SIZE;
        auto& entry = entries[idx];
        
        // Replace if this entry is deeper or same depth (always-replace strategy)
        if(entry.depth <= depth) {
            entry.hash = hash;
            entry.depth = depth;
            entry.score = score;
            entry.flag = flag;
        }
    }
    
    bool lookup(uint64_t hash, int depth, int& score, int& flag) const {
        size_t idx = hash % TT_SIZE;
        const auto& entry = entries[idx];
        
        if(entry.hash == hash && entry.depth >= depth) {
            score = entry.score;
            flag = entry.flag;
            return true;
        }
        return false;
    }
    
    void clear() {
        for(auto& entry : entries) {
            entry.hash = 0;
            entry.depth = 0;
        }
    }
    
private:
    std::vector<TranspositionEntry> entries;
};

struct MMParams {
    bool use_kp_eval = true;
    bool use_eval_mobility = true;
    bool report_partial = true;
    bool use_killer_moves = true;
    bool use_move_ordering = true;
    bool use_tt = true;  // Transposition table
    bool use_quiescence = true;  // Quiescence search for tactics
    bool use_null_move = true;  // Null move pruning

    static MMParams from_map(const ParamMap& m){
        MMParams p;
        p.use_kp_eval       = param_bool(m, "UseKPEval", true);
        p.use_eval_mobility = param_bool(m, "UseEvalMobility", true);
        p.report_partial    = param_bool(m, "ReportPartial", true);
        p.use_killer_moves  = param_bool(m, "UseKillerMoves", true);
        p.use_move_ordering = param_bool(m, "UseMoveOrdering", true);
        p.use_tt            = param_bool(m, "UseTT", true);
        p.use_quiescence    = param_bool(m, "UseQuiescence", true);
        p.use_null_move     = param_bool(m, "UseNullMove", true);
        return p;
    }
};

class MiniMax{
public:
    static int eval_ctx(
        State *state,
        int depth,
        GameHistory& history,
        int ply,
        SearchContext& ctx,
        const MMParams& p,
        int alpha,
        int beta,
        KillerMoves& killers,
        TranspositionTable& tt
    );
    
    static int quiescence_search(
        State *state,
        GameHistory& history,
        int ply,
        SearchContext& ctx,
        const MMParams& p,
        int alpha,
        int beta,
        TranspositionTable& tt
    );
    
    static SearchResult search(
        State *state,
        int depth,
        GameHistory& history,
        SearchContext& ctx
    );

    static ParamMap default_params();
    static std::vector<ParamDef> param_defs();
    
private:
    /* Move ordering helpers */
    static int move_priority(State* state, const Move& m, int depth, const KillerMoves& killers, const MMParams& p);
};
