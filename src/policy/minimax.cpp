#include <utility>
#include "state.hpp"
#include "minimax.hpp"
#include <iostream>
#include <algorithm>


/*============================================================
 * MiniMax — quiescence_search
 * Continue searching captures at leaf nodes to avoid horizon effect
 *============================================================*/
int MiniMax::quiescence_search(
    State *state,
    GameHistory& history,
    int ply,
    SearchContext& ctx,
    const MMParams& p,
    int alpha,
    int beta,
    TranspositionTable& tt
){
    ctx.nodes++;
    
    // Get the current position's static evaluation
    int stand_pat = state->evaluate(p.use_kp_eval, p.use_eval_mobility, &history);
    
    // If current position is already very good, don't search further
    if(stand_pat >= beta){
        return beta;
    }
    
    // Alpha can improve from standing pat
    if(stand_pat > alpha){
        alpha = stand_pat;
    }
    
    // Get legal moves and filter only captures
    if(state->legal_actions.empty() && state->game_state == UNKNOWN){
        state->get_legal_actions();
    }
    
    for(auto& action : state->legal_actions){
        // Check if this is a capture move
        auto to = action.second;
        int captured = state->piece_at(1 - state->player, to.first, to.second);
        
        if(captured == 0) continue;  // Skip non-captures
        
        State* next = static_cast<State*>(state->next_state(action));
        bool same = next->same_player_as_parent();
        
        int raw = quiescence_search(next, history, ply + 1, ctx, p, -beta, -alpha, tt);
        int score = same ? raw : -raw;
        delete next;
        
        if(score >= beta){
            return beta;
        }
        if(score > alpha){
            alpha = score;
        }
    }
    
    return alpha;
}


/*============================================================
 * MiniMax — move_priority
 * Score moves for ordering: captures first (MVV-LVA), then killers
 *============================================================*/
int MiniMax::move_priority(State* state, const Move& m, int depth, const KillerMoves& killers, const MMParams& p){
    // Piece values for MVV-LVA (matching config.hpp values)
    static const int PIECE_VALUES[] = {0, 10, 50, 30, 30, 90, 900};
    
    auto from = m.first;
    auto to = m.second;
    
    // Check if this move captures a piece (target square not empty)
    int captured = state->piece_at(1 - state->player, to.first, to.second);
    
    if(captured > 0){
        // Captures: score = 1000000 + (captured_value * 100 - attacker_value)
        // This ensures high-priority for captures, with MVV-LVA as tiebreaker
        int attacker = state->piece_at(state->player, from.first, from.second);
        return 1000000 + (PIECE_VALUES[captured] * 100 - PIECE_VALUES[attacker]);
    }
    
    // Check if it's a killer move (non-capture that caused cutoff)
    if(p.use_killer_moves && killers.is_killer(depth, m)){
        return 500000; // High priority but lower than captures
    }
    
    return 0;
}


/*============================================================
 * MiniMax — eval_ctx
 * Negamax with alpha-beta pruning. Caller manages memory.
 *============================================================*/
int MiniMax::eval_ctx(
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
){
    ctx.nodes++;
    if(ply > ctx.seldepth){
        ctx.seldepth = ply;
    }
    if(ctx.stop){
        return 0;
    }

    /* === Transposition table lookup === */
    if(p.use_tt){
        uint64_t hash = state->hash();
        int tt_score = 0;
        int tt_flag = 0;
        if(tt.lookup(hash, depth, tt_score, tt_flag)){
            return tt_score;  // Use cached result
        }
    }

    /* === Lazy move generation (sets game_state) === */
    if(state->legal_actions.empty() && state->game_state == UNKNOWN){
        state->get_legal_actions();
    }

    /* === Terminal / leaf checks === */

    // [ Hackathon TODO 3-1 ]
    // return the score for a winning terminal state
    // Hint: prefer faster wins by using ply.

    if(state->game_state == WIN){
    // Current player wins, prefer faster wins (smaller ply)
        return P_MAX - ply;
    } else if(state->game_state != UNKNOWN && state->game_state != DRAW) {
    // Current player loses, prefer slower losses (larger ply)
        return -(P_MAX - ply);
    }

    if(state->game_state == DRAW){
        return 0;
    }
    history.push(state->hash());
    /* === Repetition check (game-specific) === */
    int rep_score;
    if(state->check_repetition(history, rep_score)){
        if(rep_score >= 3){
            history.pop(state->hash());
            return 0;
        }
        //return rep_score;
    }
    

    if(depth <= 0){
        /* Use quiescence search if enabled to continue searching tactics */
        int score;
        if(p.use_quiescence){
            score = quiescence_search(state, history, ply, ctx, p, alpha, beta, tt);
        } else {
            score = state->evaluate(p.use_kp_eval, p.use_eval_mobility, &history);
        }
        
        /* Store in transposition table */
        if(p.use_tt){
            tt.store(state->hash(), depth, score, 0);  // flag=0 (exact)
        }
        
        history.pop(state->hash());
        return score;
    }

    /* === Null move pruning: skip a turn to get a lower bound === */
    if(p.use_null_move && depth >= 3){
        // Do a null move (skip turn) with reduced depth search
        history.push(state->hash());
        int null_score = -eval_ctx(state, depth / 2 - 1, history, ply + 1, ctx, p, -beta, -alpha + 1, killers, tt);
        history.pop(state->hash());
        
        // If null move is still good enough (>= beta), we can prune
        if(null_score >= beta){
            if(p.use_tt){
                tt.store(state->hash(), depth, beta, 1);  // flag=1 (lower bound)
            }
            return beta;
        }
    }

    /* === Sort moves for better pruning (alpha-beta efficiency) === */
    if(p.use_move_ordering && !state->legal_actions.empty()){
        std::sort(state->legal_actions.begin(), state->legal_actions.end(),
            [state, depth, &killers, &p](const Move& a, const Move& b){
                int score_a = MiniMax::move_priority(state, a, depth, killers, p);
                int score_b = MiniMax::move_priority(state, b, depth, killers, p);
                return score_a > score_b;
            }
        );
    }

    /* === Negamax loop with alpha-beta pruning === */
    int best_score = -P_MAX;
    Move best_move_at_depth;
    int alpha_orig = alpha;

    bool firstChild = true;
    for(auto& action : state->legal_actions){
        State* next = static_cast<State*>(state->next_state(action));
        bool same = next->same_player_as_parent();

        int raw = 0;
        int score = 0;

        if(firstChild){
            // Full window search for first child
            raw = eval_ctx(next, depth - 1, history, ply + 1, ctx, p, -beta, -alpha, killers, tt);
            score = same ? raw : -raw;
            firstChild = false;
        } else {
            // Null-window (PVS) search: try a narrow window first
            //int null_alpha = std::max(alpha, -P_MAX);
            raw = eval_ctx(next, depth - 1, history, ply + 1, ctx, p, -alpha - 1, alpha, killers, tt);
            score = same ? raw : -raw;

            // If the null-window search indicates this move is better than alpha,
            // we need to do a full re-search with the real window.
            if(score > alpha && score < beta){
                raw = eval_ctx(next, depth - 1, history, ply + 1, ctx, p, -beta, -alpha, killers, tt);
                score = same ? raw : -raw;
            }
        }

        delete next;

        if(score > best_score){
            best_score = score;
            best_move_at_depth = action;
        }
        if(score > alpha) alpha = score;
        if(alpha >= beta){
            // Beta cutoff: add this move as killer move for future reference
            if(p.use_killer_moves && depth > 0){
                killers.add_killer(depth, action);
            }
            break;
        }
    }

    /* Store in transposition table */
    if(p.use_tt){
        int flag = 0;  // exact
        if(best_score <= alpha_orig) flag = 2;  // upper bound (beta cutoff)
        else if(best_score >= beta) flag = 1;  // lower bound (alpha cutoff)
        tt.store(state->hash(), depth, best_score, flag);
    }

    history.pop(state->hash());
    return best_score;
}


/*============================================================
 * MiniMax — search
 *
 * Iterate legal moves, call eval_ctx, return SearchResult.
 *============================================================*/
SearchResult MiniMax::search(
    State *state,
    int depth,
    GameHistory& history,
    SearchContext& ctx
){
    ctx.reset();
    MMParams p = MMParams::from_map(ctx.params);
    SearchResult result;
    result.depth = depth;

    if(!state->legal_actions.size()){
        state->get_legal_actions();
        std::cout << "root moves: " << state->legal_actions.size() << std::endl;
    }

    /* Initialize killer moves and transposition table for this search */
    KillerMoves killers;
    TranspositionTable tt;

    /* Sort root moves for better play quality and consistency */
    if(p.use_move_ordering && !state->legal_actions.empty()){
        std::sort(state->legal_actions.begin(), state->legal_actions.end(),
            [state, depth, &killers, &p](const Move& a, const Move& b){
                int score_a = MiniMax::move_priority(state, a, depth, killers, p);
                int score_b = MiniMax::move_priority(state, b, depth, killers, p);
                return score_a > score_b;
            }
        );
    }

    int alpha = -P_MAX;
    int beta = P_MAX;
    int best_score = -P_MAX;
    int move_index = 0;
    int total_moves = (int)state->legal_actions.size();

    for(auto& action : state->legal_actions){
        /* [ Hackathon TODO 4-1 ]
         * search this move like TODO 3, but starting from the root */
        /*next: Make the move and see the new board
        same: Is it still my turn? (most games: no → enemy turn)
        raw: Ask the AI “how good is this position?”
        score: flip to negative if it’s enemy turn (negamax trick)
        delete next: clean up memory
        */
        move_index++;
        State* next = static_cast<State*>(state->next_state(action));
        bool same = next->same_player_as_parent();

        int child_alpha = same ? alpha : -beta;
        int child_beta  = same ? beta  : -alpha;
        
        int raw = eval_ctx(next, depth - 1, history, 1, ctx, p, child_alpha, child_beta, killers, tt);
        int score = same ? raw : -raw;
        delete next;

        if(score > best_score){
            // [ Hackathon TODO 4-2 ]
            // keep this move if it is the best so far
            //If this move is BETTER than all previous moves — save it as the new best!
            best_score = score; //save the new better score
            result.best_move = action;  //save the move that leads to this better score

            if(p.report_partial && ctx.on_root_update){
                ctx.on_root_update({result.best_move, best_score, depth, move_index, total_moves});
            }
        }
        if(score > alpha) alpha = score;
        if(alpha >= beta) break;
        
    }

    // [ Hackathon TODO 4-3 ]
    // update result and return
    result.score = best_score;
    return result;
}


/*============================================================
 * MiniMax — default_params / param_defs
 *============================================================*/
ParamMap MiniMax::default_params(){
    return {
        {"UseKPEval", "true"},
        {"UseEvalMobility", "true"},
        {"ReportPartial", "true"},
        {"UseKillerMoves", "true"},
        {"UseMoveOrdering", "true"},
        {"UseTT", "true"},
        {"UseQuiescence", "true"},
        {"UseNullMove", "true"},
    };
}

std::vector<ParamDef> MiniMax::param_defs(){
    return {
        {"UseKPEval", ParamDef::CHECK, "true"},
        {"UseEvalMobility", ParamDef::CHECK, "true"},
        {"ReportPartial", ParamDef::CHECK, "true"},
        {"UseKillerMoves", ParamDef::CHECK, "true"},
        {"UseMoveOrdering", ParamDef::CHECK, "true"},
        {"UseTT", ParamDef::CHECK, "true"},
        {"UseQuiescence", ParamDef::CHECK, "true"},
        {"UseNullMove", ParamDef::CHECK, "true"},
    };
}