#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

namespace FUNCTIONPARSERTYPES
{
    namespace PostProcessDetail
    {
        enum OpFlags : unsigned
        {
            FlagNone        = 0,
            FlagCommutative = 1u << 0,
            FlagReversible  = 1u << 1,
            FlagSideEffect  = 1u << 2
        };

        struct OpInfo
        {
            signed char nparams;
            unsigned nresults : 2;
            OpFlags  flags    : 3;
            unsigned len      : 3;
            unsigned reverse_op: 16;
        };

        constexpr unsigned InternalOpBase = 0x7FFF0000u;
        constexpr unsigned OpPhi          = InternalOpBase + 0;
        constexpr unsigned OpProj0        = InternalOpBase + 1;
        constexpr unsigned OpProj1        = InternalOpBase + 2;

        inline constexpr bool isVarOp(unsigned op)
        {
            return op >= VarBegin && op < InternalOpBase;
        }

        inline constexpr bool isLeafOp(unsigned op)
        {
            return isVarOp(op) || op == cImmed;
        }

        constexpr OpInfo getOpInfo(unsigned op)
        {
            switch(op)
            {
                #define o(c, funcname, nparams, options) case c: return { (signed char)(op==cIf ? 1 : nparams), (op!=cIf), \
                                                                          (op==cHypot||op==cMax||op==cMin) \
                                                                             ? FlagCommutative \
                                                                             : FlagNone, \
                                                                          (op==cIf ? 3u : 1u), op };
                FUNCTIONPARSER_LIST_FUNCTION_OPCODES(o)
                #undef o
                case cAbsIf: return getOpInfo(cIf);
                case cJump:                                      return { 0, 0, FlagNone, 3, op };
                case cNeg: case cNot: case cNotNot:
                case cDeg: case cRad: case cSqr: case cRSqrt:
                case cAbsNot: case cAbsNotNot: case cInv:        return { 1, 1, FlagNone, 1, op };
                case cSinCos: case cSinhCosh:                    return { 1, 2, FlagNone, 1, op };
                case cAdd: case cMul: case cEqual: case cNEqual:
                case cAnd: case cOr: case cAbsAnd: case cAbsOr:  return { 2, 1, FlagCommutative, 1, op };
                case cSub:                                       return { 2, 1, FlagReversible, 1, cRSub };
                case cRSub:                                      return { 2, 1, FlagReversible, 1, cSub };
                case cDiv:                                       return { 2, 1, FlagReversible, 1, cRDiv };
                case cRDiv:                                      return { 2, 1, FlagReversible, 1, cDiv };
                case cLess:                                      return { 2, 1, FlagReversible, 1, cGreater };
                case cGreater:                                   return { 2, 1, FlagReversible, 1, cLess };
                case cLessOrEq:                                  return { 2, 1, FlagReversible, 1, cGreaterOrEq };
                case cGreaterOrEq:                               return { 2, 1, FlagReversible, 1, cLessOrEq };
                case cMod: case cLog2by:                         return { 2, 1, FlagNone, 1, op };
                case cFma: case cFms:                            return { 3, 1, FlagNone, 1, op };
                case cFmma: case cFmms:                          return { 4, 1, FlagNone, 1, op };
                case cFCall: case cPCall:                        return { -1, 1, FlagSideEffect, 2, op };
                case cFetch:                                     return { 0, 0, FlagNone, 2, op };
                case cPopNMov:                                   return { 0, 0, FlagNone, 3, op };
                default:                                         return { 0, 0, FlagNone, 1, op };
            }
        }

        struct Node
        {
            unsigned op = cNop;
            unsigned extra = 0; // func index for FCall/PCall, or immed pool index for cImmed
            int block = 0;
            std::vector<int> args;
            bool has_side_effect = false;
            bool live = false;
            int replace_with = -1;
        };

        struct BasicBlock
        {
            std::size_t start_ip = 0;
            std::size_t end_ip = 0;
            unsigned term_op = cNop; // cNop (fallthrough), cJump, cIf, cAbsIf
            int then_blk = -1;       // fallthrough or jump target
            int else_blk = -1;       // branch target for cIf/cAbsIf
            int cond_node = -1;
            std::size_t entry_dp = 0;
            bool dp_set = false;
            bool reachable = false;
            std::vector<int> preds;
            std::vector<int> entry_stack;
            std::vector<int> exit_stack;
            std::vector<int> side_effect_nodes;
        };

        struct ExprKey
        {
            unsigned op;
            unsigned extra;
            std::vector<int> args;

            bool operator==(const ExprKey& o) const = default;
        };

        struct ExprKeyHash
        {
            std::size_t operator()(const ExprKey& k) const
            {
                std::size_t h = k.op * 2654435761u ^ (k.extra * 40503u);
                for(int a : k.args)
                {
                    h ^= std::size_t(a) + 0x9e3779b9u + (h << 6) + (h >> 2);
                }
                return h;
            }
        };
    }
}

template<typename Value_t, typename F, typename P>
static std::size_t PostProcess(std::vector<unsigned>& bytecode, std::vector<Value_t>& immed,
                        F&& fcall_num_params,
                        P&& pcall_num_params)
{
    using namespace FUNCTIONPARSERTYPES;
    using namespace PostProcessDetail;

    /*fprintf(stderr, "Input:");
    for(auto w: bytecode) fprintf(stderr, " %u", w);
    fprintf(stderr, "\n"); fflush(stderr);*/

    if(bytecode.empty())
    {
        immed.clear();
        return 0;
    }

    // -----------------------------------------------------------------
    // 1. Discover basic block leaders
    // -----------------------------------------------------------------
    std::vector<std::size_t> leaders;
    leaders.push_back(0);
    for(std::size_t ip = 0; ip < bytecode.size(); )
    {
        unsigned op = bytecode[ip];
        unsigned len = getOpInfo(op).len;
        if(op == cIf || op == cAbsIf || op == cJump)
        {
            std::size_t target = std::size_t(bytecode[ip + 1]) + 1;
            if(target < bytecode.size())
            {
                leaders.push_back(target);
            }
            if(ip + len < bytecode.size())
            {
                leaders.push_back(ip + len);
            }
        }
        ip += len;
    }
    std::sort(leaders.begin(), leaders.end());
    leaders.erase(std::unique(leaders.begin(), leaders.end()), leaders.end());

    std::unordered_map<std::size_t, int> ip_to_blk;
    std::vector<BasicBlock> blocks(leaders.size());
    for(std::size_t i = 0; i < leaders.size(); ++i)
    {
        blocks[i].start_ip = leaders[i];
        blocks[i].end_ip = (i + 1 < leaders.size()) ? leaders[i + 1] : bytecode.size();
        ip_to_blk[leaders[i]] = int(i);
    }
    const int exit_blk = int(blocks.size());
    blocks.push_back(BasicBlock{ bytecode.size(), bytecode.size(), cNop, -1, -1, -1, 0, false, false, {}, {}, {}, {} });
    ip_to_blk[bytecode.size()] = exit_blk;

    // Wire CFG edges & propagate reachability
    blocks[0].reachable = true;
    blocks[0].entry_dp = 0;
    blocks[0].dp_set = true;

    for(int b = 0; b < exit_blk; ++b)
    {
        if(!blocks[b].reachable)
        {
            continue;
        }
        std::size_t last_ip = blocks[b].start_ip;
        std::size_t ip = blocks[b].start_ip;
        while(ip < blocks[b].end_ip)
        {
            last_ip = ip;
            ip += getOpInfo(bytecode[ip]).len;
        }
        unsigned last_op = bytecode[last_ip];
        if(last_op == cJump)
        {
            std::size_t target = std::size_t(bytecode[last_ip + 1]) + 1;
            int tb = ip_to_blk[target];
            blocks[b].term_op = cJump;
            blocks[b].then_blk = tb;
            blocks[tb].reachable = true;
            blocks[tb].preds.push_back(b);
            if(!blocks[tb].dp_set)
            {
                blocks[tb].entry_dp = bytecode[last_ip + 2];
                blocks[tb].dp_set = true;
            }
        }
        else if(last_op == cIf || last_op == cAbsIf)
        {
            int fall_b = ip_to_blk[blocks[b].end_ip];
            std::size_t target = std::size_t(bytecode[last_ip + 1]) + 1;
            int else_b = ip_to_blk[target];
            blocks[b].term_op = last_op;
            blocks[b].then_blk = fall_b;
            blocks[b].else_blk = else_b;
            blocks[fall_b].reachable = true;
            blocks[fall_b].preds.push_back(b);
            blocks[else_b].reachable = true;
            blocks[else_b].preds.push_back(b);
            if(!blocks[else_b].dp_set)
            {
                blocks[else_b].entry_dp = bytecode[last_ip + 2];
                blocks[else_b].dp_set = true;
            }
        }
        else
        {
            int fall_b = ip_to_blk[blocks[b].end_ip];
            blocks[b].term_op = cNop;
            blocks[b].then_blk = fall_b;
            blocks[fall_b].reachable = true;
            blocks[fall_b].preds.push_back(b);
        }
    }

    // -----------------------------------------------------------------
    // 2. Symbolic Execution into SSA DAG
    // -----------------------------------------------------------------
    std::vector<Node> nodes;
    auto makeNode = [&](unsigned op, unsigned extra, int blk, std::vector<int>&& args, bool side_eff = false) -> int
    {
        int id = int(nodes.size());
        nodes.push_back(Node{ op, extra, blk, std::move(args), side_eff, false, -1 });
        return id;
    };

    auto resolve = [&](int id) -> int
    {
        while(id >= 0 && nodes[id].replace_with >= 0)
        {
            id = nodes[id].replace_with;
        }
        return id;
    };

    // Process blocks in forward order (valid topological order since jumps are forward-only)
    for(int b = 0; b <= exit_blk; ++b)
    {
        if(!blocks[b].reachable)
        {
            continue;
        }
        // Merge incoming stacks
        if(!blocks[b].preds.empty())
        {
            if(b == exit_blk)
            {
                // At exit, only the top-of-stack return value matters
                int first_val = blocks[blocks[b].preds[0]].exit_stack.back();
                bool all_same = true;
                std::vector<int> phi_args;
                for(int p : blocks[b].preds)
                {
                    int v = blocks[p].exit_stack.back();
                    phi_args.push_back(v);
                    if(v != first_val)
                    {
                        all_same = false;
                    }
                }
                blocks[b].entry_stack.push_back(all_same ? first_val : makeNode(OpPhi, 0, b, std::move(phi_args)));
            }
            else
            {
                std::size_t h = blocks[blocks[b].preds[0]].exit_stack.size();
                for(int p : blocks[b].preds)
                {
                    h = std::min(h, blocks[p].exit_stack.size());
                }
                blocks[b].entry_stack.resize(h);
                for(std::size_t s = 0; s < h; ++s)
                {
                    int first_val = blocks[blocks[b].preds[0]].exit_stack[s];
                    bool all_same = true;
                    std::vector<int> phi_args;
                    for(int p : blocks[b].preds)
                    {
                        int v = blocks[p].exit_stack[s];
                        phi_args.push_back(v);
                        if(v != first_val)
                        {
                            all_same = false;
                        }
                    }
                    blocks[b].entry_stack[s] = all_same ? first_val : makeNode(OpPhi, 0, b, std::move(phi_args));
                }
            }
        }

        if(b == exit_blk)
        {
            blocks[b].exit_stack = blocks[b].entry_stack;
            continue;
        }

        std::vector<int> st = blocks[b].entry_stack;
        std::size_t dp = blocks[b].entry_dp;

        for(std::size_t ip = blocks[b].start_ip; ip < blocks[b].end_ip; )
        {
            unsigned op = bytecode[ip];
            unsigned len = getOpInfo(op).len;

            if(op == cNop || op == cJump)
            {
                // No stack effect
            }
            else if(op == cIf || op == cAbsIf)
            {
                blocks[b].cond_node = st.back();
                st.pop_back();
            }
            else if(op == cDup)
            {
                st.push_back(st.back());
            }
            else if(op == cFetch)
            {
                st.push_back(st[bytecode[ip + 1]]);
            }
            else if(op == cPopNMov)
            {
                unsigned dst = bytecode[ip + 1];
                unsigned src = bytecode[ip + 2];
                int val = st[src];
                st.resize(dst + 1);
                st[dst] = val;
            }
            else if(op == cImmed)
            {
                st.push_back(makeNode(cImmed, unsigned(dp++), b, {}));
            }
            else if(op >= VarBegin)
            {
                st.push_back(makeNode(op, 0, b, {}));
            }
            else if(op == cFCall || op == cPCall)
            {
                unsigned fn_idx = bytecode[ip + 1];
                int nparams = (op == cFCall) ? int(fcall_num_params(fn_idx))
                                             : int(pcall_num_params(fn_idx));
                std::vector<int> args(nparams);
                for(int i = nparams - 1; i >= 0; --i)
                {
                    args[i] = st.back();
                    st.pop_back();
                }
                int nid = makeNode(op, fn_idx, b, std::move(args), true);
                blocks[b].side_effect_nodes.push_back(nid);
                st.push_back(nid);
            }
            else
            {
                OpInfo info = getOpInfo(op);
                std::vector<int> args(info.nparams);
                for(int i = info.nparams - 1; i >= 0; --i)
                {
                    args[i] = st.back();
                    st.pop_back();
                }
                int nid = makeNode(op, 0, b, std::move(args));
                if(info.nresults == 2)
                {
                    st.push_back(makeNode(OpProj0, 0, b, { nid }));
                    st.push_back(makeNode(OpProj1, 0, b, { nid }));
                }
                else if(info.nresults == 1)
                {
                    st.push_back(nid);
                }
            }
            ip += len;
        }

        blocks[b].exit_stack = std::move(st);
        if(blocks[b].term_op != cJump && blocks[b].then_blk >= 0 && !blocks[blocks[b].then_blk].dp_set)
        {
            blocks[blocks[b].then_blk].entry_dp = dp;
            blocks[blocks[b].then_blk].dp_set = true;
        }
    }

    // -----------------------------------------------------------------
    // 3. Dead Code Elimination (mark live)
    // -----------------------------------------------------------------
    auto runDCE = [&]()
    {
        for(auto& n : nodes)
        {
            n.live = false;
        }
        std::vector<int> worklist;
        auto mark = [&](int id)
        {
            id = resolve(id);
            if(id >= 0 && !nodes[id].live)
            {
                nodes[id].live = true;
                worklist.push_back(id);
            }
        };

        if(!blocks[exit_blk].exit_stack.empty())
        {
            mark(blocks[exit_blk].exit_stack.back());
        }
        for(int b = 0; b < exit_blk; ++b)
        {
            if(!blocks[b].reachable)
            {
                continue;
            }
            if((blocks[b].term_op == cIf || blocks[b].term_op == cAbsIf) &&
               blocks[b].then_blk != blocks[b].else_blk)
            {
                mark(blocks[b].cond_node);
            }
            for(int se : blocks[b].side_effect_nodes)
            {
                mark(se);
            }
        }
        while(!worklist.empty())
        {
            int id = worklist.back();
            worklist.pop_back();
            for(int& a : nodes[id].args)
            {
                a = resolve(a);
                mark(a);
            }
        }
    };

    runDCE();

    // -----------------------------------------------------------------
    // 4. Local/Dominating CSE & SinCos / SinhCosh Fusion
    // -----------------------------------------------------------------
    auto runCSE = [&]()
    {
        // Canonicalize commutative binary ops and hash-cons within each block
        std::unordered_map<ExprKey, int, ExprKeyHash> table;
        for(int b = 0; b < exit_blk; ++b)
        {
            if(!blocks[b].reachable)
            {
                continue;
            }
            // Only share across blocks if block 0 dominates; otherwise clear per block
            if(b > 0 && blocks[b].preds.size() != 1)
            {
                table.clear();
            }
            for(int id = 0; id < int(nodes.size()); ++id)
            {
                if(!nodes[id].live || nodes[id].block != b || nodes[id].replace_with >= 0)
                {
                    continue;
                }
                Node& n = nodes[id];
                for(int& a : n.args)
                {
                    a = resolve(a);
                }
                if(n.op == cImmed || n.has_side_effect || n.op == OpPhi)
                {
                    continue;
                }
                ExprKey key{ n.op, n.extra, n.args };
                OpInfo info = getOpInfo(n.op);
                if((info.flags & FlagCommutative) && key.args.size() == 2 && key.args[0] > key.args[1])
                {
                    std::swap(key.args[0], key.args[1]);
                }
                auto it = table.find(key);
                if(it != table.end() && (nodes[it->second].block == b || nodes[it->second].block == 0))
                {
                    n.replace_with = it->second;
                }
                else
                {
                    table[key] = id;
                }
            }
        }
        runDCE();
    };

    auto runTrigFusion = [&](bool hyperbolic)
    {
        // Group live trig/hyperbolic ops by (block, arg_node)
        std::map<std::pair<int, int>, std::vector<int>> groups;
        for(int id = 0; id < int(nodes.size()); ++id)
        {
            if(!nodes[id].live || nodes[id].replace_with >= 0)
            {
                continue;
            }
            unsigned op = nodes[id].op;
            bool match = hyperbolic
                ? (op == cSinh || op == cCosh || op == cTanh || op == cSinhCosh)
                : (op == cSin || op == cCos || op == cTan || op == cCot ||
                   op == cSec || op == cCsc || op == cSinCos);
            if(match)
            {
                groups[{ nodes[id].block, resolve(nodes[id].args[0]) }].push_back(id);
            }
        }

        bool changed = false;
        for(auto& kv : groups)
        {
            auto& list = kv.second;
            if(list.size() < 2)
            {
                continue;
            }
            int blk = kv.first.first;
            int arg = kv.first.second;
            unsigned fused_op = hyperbolic ? cSinhCosh : cSinCos;

            int sc_node = -1;
            for(int id : list)
            {
                if(nodes[id].op == fused_op)
                {
                    sc_node = id;
                    break;
                }
            }
            if(sc_node < 0)
            {
                sc_node = makeNode(fused_op, 0, blk, { arg });
            }
            int s_node = makeNode(OpProj0, 0, blk, { sc_node });
            int c_node = makeNode(OpProj1, 0, blk, { sc_node });

            for(int id : list)
            {
                unsigned op = nodes[id].op;
                if(op == fused_op)
                {
                    continue;
                }
                if(op == cSin || op == cSinh)      nodes[id].replace_with = s_node;
                else if(op == cCos || op == cCosh) nodes[id].replace_with = c_node;
                else if(op == cCsc)                nodes[id].replace_with = makeNode(cInv, 0, blk, { s_node });
                else if(op == cSec)                nodes[id].replace_with = makeNode(cInv, 0, blk, { c_node });
                else if(op == cTan || op == cTanh) nodes[id].replace_with = makeNode(cDiv, 0, blk, { s_node, c_node });
                else if(op == cCot)                nodes[id].replace_with = makeNode(cDiv, 0, blk, { c_node, s_node });
                changed = true;
            }
        }
        if(changed)
        {
            runDCE();
        }
    };

    auto runFmaFusion = [&]()
    {
        std::vector<int> use_count(nodes.size(), 0);
        for(int id = 0; id < int(nodes.size()); ++id)
        {
            if(!nodes[id].live || nodes[id].replace_with >= 0)
            {
                continue;
            }
            for(int a : nodes[id].args)
            {
                ++use_count[resolve(a)];
            }
        }
        if(!blocks[exit_blk].exit_stack.empty())
        {
            ++use_count[resolve(blocks[exit_blk].exit_stack.back())];
        }
        for(int b = 0; b < exit_blk; ++b)
        {
            if(blocks[b].reachable &&
               (blocks[b].term_op == cIf || blocks[b].term_op == cAbsIf) &&
               blocks[b].then_blk != blocks[b].else_blk)
            {
                ++use_count[resolve(blocks[b].cond_node)];
            }
        }

        auto isSingleUseMul = [&](int id) -> bool
        {
            return nodes[id].op == cMul && nodes[id].replace_with < 0 && use_count[id] == 1;
        };

        bool changed = false;
        for(int id = 0; id < int(nodes.size()); ++id)
        {
            if(!nodes[id].live || nodes[id].replace_with >= 0)
            {
                continue;
            }
            Node& n = nodes[id];
            if(n.op == cAdd)
            {
                int a = resolve(n.args[0]);
                int b = resolve(n.args[1]);
                bool a_mul = isSingleUseMul(a);
                bool b_mul = isSingleUseMul(b);

                if(a_mul && b_mul)
                {
                    n.op = cFmma;
                    n.args = { resolve(nodes[a].args[0]), resolve(nodes[a].args[1]),
                               resolve(nodes[b].args[0]), resolve(nodes[b].args[1]) };
                    changed = true;
                }
                else if(a_mul)
                {
                    n.op = cFma;
                    n.args = { resolve(nodes[a].args[0]), resolve(nodes[a].args[1]), b };
                    changed = true;
                }
                else if(b_mul)
                {
                    n.op = cFma;
                    n.args = { resolve(nodes[b].args[0]), resolve(nodes[b].args[1]), a };
                    changed = true;
                }
            }
            else if(n.op == cSub || n.op == cRSub)
            {
                int lhs = resolve(n.args[n.op == cSub ? 0 : 1]);
                int rhs = resolve(n.args[n.op == cSub ? 1 : 0]);
                bool lhs_mul = isSingleUseMul(lhs);
                bool rhs_mul = isSingleUseMul(rhs);

                if(lhs_mul && rhs_mul)
                {
                    n.op = cFmms;
                    n.args = { resolve(nodes[lhs].args[0]), resolve(nodes[lhs].args[1]),
                               resolve(nodes[rhs].args[0]), resolve(nodes[rhs].args[1]) };
                    changed = true;
                }
                else if(lhs_mul)
                {
                    n.op = cFms;
                    n.args = { resolve(nodes[lhs].args[0]), resolve(nodes[lhs].args[1]), rhs };
                    changed = true;
                }
            }
        }
        if(changed)
        {
            runDCE();
        }
    };
    runCSE();
    runTrigFusion(false);
    runTrigFusion(true);
    runFmaFusion();
    runCSE();

    // -----------------------------------------------------------------
    // 5. Stack-Aware Code Generation
    // -----------------------------------------------------------------
    // Count total uses of every live node
    std::vector<int> rem_uses(nodes.size(), 0);
    for(int id = 0; id < int(nodes.size()); ++id)
    {
        if(!nodes[id].live)
        {
            continue;
        }
        for(int a : nodes[id].args)
        {
            ++rem_uses[resolve(a)];
        }
    }
    if(!blocks[exit_blk].exit_stack.empty())
    {
        ++rem_uses[resolve(blocks[exit_blk].exit_stack.back())];
    }
    for(int b = 0; b < exit_blk; ++b)
    {
        if(blocks[b].reachable &&
           (blocks[b].term_op == cIf || blocks[b].term_op == cAbsIf) &&
           blocks[b].then_blk != blocks[b].else_blk)
        {
            ++rem_uses[resolve(blocks[b].cond_node)];
        }
    }

    std::vector<unsigned> out_bc;
    std::vector<Value_t> out_immed;
    std::vector<int> stack;

    auto findOnStack = [&](int id) -> int
    {
        for(int i = int(stack.size()) - 1; i >= 0; --i)
        {
            if(stack[i] == id)
            {
                return i;
            }
        }
        return -1;
    };

    std::vector<bool> node_emitted(nodes.size(), false);
    std::size_t stack_floor = 0;
    auto emitValue = [&](auto& self, int id, bool consumed = true) -> void
    {
        id = resolve(id);
        const Node& n = nodes[id];

        // If already on stack and non-leaf, reuse it
        if(!isLeafOp(n.op))
        {
            int pos = findOnStack(id);
            if(pos >= 0)
            {
                if(pos == int(stack.size()) - 1 && std::size_t(pos) >= stack_floor && rem_uses[id] == 1)
                {
                    return; // Already on top and this is its last use
                }
                if(pos == int(stack.size()) - 1)
                {
                    out_bc.push_back(cDup);
                }
                else
                {
                    out_bc.push_back(cFetch);
                    out_bc.push_back(unsigned(pos));
                }
                stack.push_back(id);
                return;
            }
        }

        // Leaf nodes
        if(n.op == cImmed)
        {
            out_bc.push_back(cImmed);
            out_immed.push_back(immed[n.extra]);
            stack.push_back(id);
            return;
        }
        if(isVarOp(n.op))
        {
            out_bc.push_back(n.op);
            stack.push_back(id);
            return;
        }

        auto emitSinCosNode = [&](auto& self_emit, int sc_id) -> void
        {
            const Node& sc = nodes[sc_id];
            self_emit(self_emit, sc.args[0]);
            --rem_uses[resolve(sc.args[0])];
            stack.pop_back();
            out_bc.push_back(sc.op);

            int p0 = -1, p1 = -1;
            for(int k = 0; k < int(nodes.size()); ++k)
            {
                if(nodes[k].live && nodes[k].replace_with < 0 &&
                   (nodes[k].op == OpProj0 || nodes[k].op == OpProj1) &&
                   resolve(nodes[k].args[0]) == sc_id)
                {
                    if(nodes[k].op == OpProj0) p0 = k;
                    else p1 = k;
                }
            }
            stack.push_back(p0);
            stack.push_back(p1);
        };

        auto preEmitPairs = [&](auto& self_pre, auto& self_emit, int id) -> void
        {
            id = resolve(id);
            const Node& n = nodes[id];
            if(isLeafOp(n.op) || n.op == OpPhi || n.has_side_effect || findOnStack(id) >= 0)
            {
                return;
            }
            if(n.op == OpProj0 || n.op == OpProj1)
            {
                int sc_id = resolve(n.args[0]);
                bool on_stack = false;
                for(int s : stack)
                {
                    if(s >= 0 && (nodes[s].op == OpProj0 || nodes[s].op == OpProj1) &&
                       resolve(nodes[s].args[0]) == sc_id)
                    {
                        on_stack = true;
                        break;
                    }
                }
                if(!on_stack)
                {
                    self_pre(self_pre, self_emit, nodes[sc_id].args[0]);
                    emitSinCosNode(self_emit, sc_id);
                }
                return;
            }
            for(int a : n.args)
            {
                self_pre(self_pre, self_emit, a);
            }
        };

        // Projection from cSinCos / cSinhCosh: emit the pair op
        if(n.op == OpProj0 || n.op == OpProj1)
        {
            int sc_id = resolve(n.args[0]);
            emitSinCosNode(self, sc_id);
            if(n.op == OpProj0 && stack.back() >= 0)
            {
                // p0 is at stack.size() - 2, p1 is on top
                out_bc.push_back(cFetch);
                out_bc.push_back(unsigned(stack.size() - 2));
                stack.push_back(id);
            }
            return;
        }

        // Binary op with commutativity / reverse-op stack-top optimization
        OpInfo info = getOpInfo(n.op);
        unsigned emit_op = n.op;
        std::vector<int> ordered_args = n.args;

        if(ordered_args.size() == 2 && ((info.flags & FlagCommutative) || (info.flags & FlagReversible)))
        {
            int a = resolve(ordered_args[0]);
            int b = resolve(ordered_args[1]);

            bool top_is_b = (!stack.empty() && stack.back() == b);
            bool sub_is_a = (stack.size() >= 2 && stack[stack.size() - 2] == a && rem_uses[a] == 1);
            bool top_is_a = (!stack.empty() && stack.back() == a);
            bool sub_is_b = (stack.size() >= 2 && stack[stack.size() - 2] == b && rem_uses[b] == 1);

            if(!(sub_is_a && top_is_b && rem_uses[b] == 1))
            {
                if((sub_is_b && top_is_a && rem_uses[a] == 1) || (top_is_b && !top_is_a))
                {
                    std::swap(ordered_args[0], ordered_args[1]);
                    if(info.flags & FlagReversible)
                    {
                        emit_op = info.reverse_op;
                    }
                }
            }
        }
        else if((n.op == cFma || n.op == cFms) && ordered_args.size() == 3)
        {
            int a = resolve(ordered_args[0]);
            int b = resolve(ordered_args[1]);
            if(!stack.empty() && stack.back() == b && rem_uses[b] == 1 && stack.back() != a)
            {
                std::swap(ordered_args[0], ordered_args[1]);
            }
        }

        // Materialize arguments in order
        bool can_direct_pair = (ordered_args.size() == 2);
        if(can_direct_pair)
        {
            int a = resolve(ordered_args[0]);
            int b = resolve(ordered_args[1]);
            can_direct_pair = (nodes[a].op == OpProj0 && nodes[b].op == OpProj1 &&
                               resolve(nodes[a].args[0]) == resolve(nodes[b].args[0]) &&
                               findOnStack(a) < 0 && findOnStack(b) < 0 &&
                               rem_uses[a] == 1 && rem_uses[b] == 1);
        }
        if(!can_direct_pair && ordered_args.size() >= 2)
        {
            for(std::size_t i = 1; i < ordered_args.size(); ++i)
            {
                preEmitPairs(preEmitPairs, self, ordered_args[i]);
            }
        }
        for(std::size_t i = 0; i < ordered_args.size(); ++i)
        {
            int a = resolve(ordered_args[i]);
            if(i == 0 && stack.size() >= stack_floor + ordered_args.size())
            {
                bool match = true;
                for(std::size_t j = 0; j < ordered_args.size(); ++j)
                {
                    int aj = resolve(ordered_args[j]);
                    if(stack[stack.size() - ordered_args.size() + j] != aj || rem_uses[aj] != 1)
                    {
                        match = false;
                        break;
                    }
                }
                if(match)
                {
                    break;
                }
            }

            // Direct pair emission for (OpProj0, OpProj1) of the same cSinCos/cSinhCosh
            if(i + 1 < ordered_args.size())
            {
                int b = resolve(ordered_args[i + 1]);
                if(nodes[a].op == OpProj0 && nodes[b].op == OpProj1 &&
                   resolve(nodes[a].args[0]) == resolve(nodes[b].args[0]) &&
                   findOnStack(a) < 0 && findOnStack(b) < 0 &&
                   rem_uses[a] == 1 && rem_uses[b] == 1)
                {
                    emitSinCosNode(self, resolve(nodes[a].args[0]));
                    ++i; // consumed both a and b
                    continue;
                }
            }

            if(i == 1 && ordered_args.size() == 2 &&
               ((info.flags & FlagCommutative) || (info.flags & FlagReversible)) &&
               stack.size() >= stack_floor + 2 &&
               stack[stack.size() - 2] == a && rem_uses[a] == 1)
            {
                if(info.flags & FlagReversible)
                {
                    emit_op = getOpInfo(emit_op).reverse_op;
                }
                continue;
            }

            int uses_in_op = 0;
            for(std::size_t j = i; j < ordered_args.size(); ++j)
                if(resolve(ordered_args[j]) == a)
                    ++uses_in_op;
            bool keep_copy = (rem_uses[a] > uses_in_op);

            std::size_t saved_floor = stack_floor;
            if(i > 0)
            {
                stack_floor = stack.size();
            }
            self(self, a, keep_copy);
            stack_floor = saved_floor;
        }

        if(!node_emitted[id])
        {
            node_emitted[id] = true;
            for(int a : ordered_args)
            {
                --rem_uses[resolve(a)];
            }
        }
        for(std::size_t i = 0; i < ordered_args.size(); ++i)
        {
            stack.pop_back();
        }
        /*for(int a : ordered_args)
        {
            --rem_uses[resolve(a)];
            stack.pop_back();
        }*/

        out_bc.push_back(emit_op);
        if(emit_op == cFCall || emit_op == cPCall)
        {
            out_bc.push_back(n.extra);
        }
        stack.push_back(id);

        if(consumed && stack_floor == 0 && !isLeafOp(n.op) && rem_uses[id] > 1)
        {
            out_bc.push_back(cDup);
            stack.push_back(id);
        }
    };

    // Emit single-block or multi-block CFG
    struct JumpPatch
    {
        std::size_t bc_pos;
        int target_blk;
    };
    std::vector<JumpPatch> patches;
    std::vector<std::size_t> blk_start_ip(blocks.size(), 0);
    std::vector<std::size_t> blk_start_dp(blocks.size(), 0);

    // Linearize reachable blocks in topological order
    std::vector<int> order;
    for(int b = 0; b <= exit_blk; ++b)
    {
        if(blocks[b].reachable)
        {
            order.push_back(b);
        }
    }

    std::vector<std::vector<int>> blk_entry_stack(blocks.size());
    std::vector<bool> blk_entry_stack_set(blocks.size(), false);
    std::vector<int> blk_entry_pred(blocks.size(), -1);
    blk_entry_stack_set[0] = true;

    auto recordEntryStack = [&](int target_b, int from_b)
    {
        if(target_b >= 0 && !blk_entry_stack_set[target_b])
        {
            blk_entry_stack[target_b] = stack;
            blk_entry_pred[target_b] = from_b;
            blk_entry_stack_set[target_b] = true;
        }
    };

    for(std::size_t oi = 0; oi < order.size(); ++oi)
    {
        int b = order[oi];
        blk_start_ip[b] = out_bc.size();
        blk_start_dp[b] = out_immed.size();

        if(blk_entry_stack_set[b])
        {
            stack = blk_entry_stack[b];

            // Remap incoming predecessor values on stack to this block's Phi nodes
            int from_p = blk_entry_pred[b];
            if(from_p >= 0 && blocks[b].preds.size() > 1)
            {
                int pred_idx = -1;
                for(std::size_t pi = 0; pi < blocks[b].preds.size(); ++pi)
                {
                    if(blocks[b].preds[pi] == from_p)
                    {
                        pred_idx = int(pi);
                        break;
                    }
                }
                if(pred_idx >= 0)
                {
                    for(int slot_id : blocks[b].entry_stack)
                    {
                        int phi_id = resolve(slot_id);
                        if(nodes[phi_id].live && nodes[phi_id].op == OpPhi && nodes[phi_id].block == b)
                        {
                            int inc = resolve(nodes[phi_id].args[pred_idx]);
                            int pos = findOnStack(inc);
                            if(pos >= 0)
                            {
                                stack[pos] = phi_id;
                            }
                        }
                    }
                }
            }
        }

        if(b == exit_blk)
        {
            break;
        }

        // Emit side-effecting calls in this block first if not yet emitted
        for(int se : blocks[b].side_effect_nodes)
        {
            if(findOnStack(se) < 0)
            {
                emitValue(emitValue, se, false);
            }
        }

        int next_b = (oi + 1 < order.size()) ? order[oi + 1] : -1;

        if((blocks[b].term_op == cIf || blocks[b].term_op == cAbsIf) &&
           blocks[b].then_blk != blocks[b].else_blk)
        {
            int cond = resolve(blocks[b].cond_node);
            emitValue(emitValue, cond);
            --rem_uses[cond];
            stack.pop_back();

            recordEntryStack(blocks[b].then_blk, b);
            recordEntryStack(blocks[b].else_blk, b);

            patches.push_back({ out_bc.size(), blocks[b].else_blk });
            out_bc.push_back(blocks[b].term_op);
            out_bc.push_back(0);
            out_bc.push_back(0);
        }
        else
        {
            if(!blocks[b].exit_stack.empty())
            {
                int topv = resolve(blocks[b].exit_stack.back());
                if(blocks[b].then_blk == exit_blk || nodes[topv].live)
                {
                    emitValue(emitValue, topv, false);
                }
            }

            recordEntryStack(blocks[b].then_blk, b);

            if(blocks[b].then_blk >= 0 && blocks[b].then_blk != next_b)
            {
                patches.push_back({ out_bc.size(), blocks[b].then_blk });
                out_bc.push_back(cJump);
                out_bc.push_back(0);
                out_bc.push_back(0);
            }
        }
    }

    // Patch all IP and DP targets
    for(const auto& p : patches)
    {
        out_bc[p.bc_pos + 1] = unsigned(blk_start_ip[p.target_blk] - 1);
        out_bc[p.bc_pos + 2] = unsigned(blk_start_dp[p.target_blk]);
    }

    bytecode = std::move(out_bc);
    immed = std::move(out_immed);

    // Compute exact maximum stack depth across all forward control-flow paths
    std::vector<int> saved_sp(bytecode.size(), std::numeric_limits<int>::min());
    int sp = -1;
    int max_depth = 0;

    for(std::size_t ip = 0; ip < bytecode.size(); )
    {
        if(saved_sp[ip] != std::numeric_limits<int>::min())
        {
            sp = saved_sp[ip];
        }

        unsigned op = bytecode[ip];
        unsigned len = getOpInfo(op).len;

        if(op == cNop)
        {
            // No stack change
        }
        else if(op == cJump)
        {
            std::size_t target = std::size_t(bytecode[ip + 1]) + 1;
            if(target < bytecode.size())
            {
                saved_sp[target] = sp;
            }
        }
        else if(op == cIf || op == cAbsIf)
        {
            --sp;
            std::size_t target = std::size_t(bytecode[ip + 1]) + 1;
            if(target < bytecode.size())
            {
                saved_sp[target] = sp;
            }
        }
        else if(op == cDup || op == cFetch || op == cImmed || isVarOp(op))
        {
            ++sp;
        }
        else if(op == cPopNMov)
        {
            sp = int(bytecode[ip + 1]);
        }
        else if(op == cFCall || op == cPCall)
        {
            unsigned fn_idx = bytecode[ip + 1];
            int nparams = (op == cFCall) ? int(fcall_num_params(fn_idx))
                                         : int(pcall_num_params(fn_idx));
            sp += 1 - nparams;
        }
        else
        {
            OpInfo info = getOpInfo(op);
            sp += info.nresults - info.nparams;
        }

        max_depth = std::max(max_depth, sp + 1);
        ip += len;
    }

    return std::size_t(max_depth);
}
