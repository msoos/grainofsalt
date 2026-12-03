#ifndef RUNCONFIG_H
#define RUNCONFIG_H

#include <sys/types.h>
#include <vector>
#include <stack>
#include <string>
#include <filesystem>

#include "MersenneTwister.h"
#include "variables.h"
#include "cipherdesc.h"

namespace fs = std::filesystem;
using std::stack;
using std::vector;
using std::string;

class MonoStack;

/// Settings and shared state of one generator run; the cipher itself is in cpd.
struct RunConfig
{
    void reserve_vars(); ///<Call after load_cipher(), once outputs is set
    void set_shift(uint which_sr, uint to_what);

    uint init_clock = 0; ///<cpd.init_clock, or 0 with --init no
    uint outputs = 0;
    uint no_ciphers = 1; ///<The number of ciphers (i.e. stuff that produces outputs)
    vector<uint> sr_shift;
    bool mixed_shifts = false;

    bool verbose = false;
    uint max_karnaugh_table = 0; ///<Max number of variables in a Karnaugh table
    uint xor_cut_len = 7;
    bool print_stats = false;
    string cnfDir = "satfiles";
    string outName; ///<If set, output files are outName-<n>.cnf etc.
    bool writeCNF = true;
    bool writeANF = false;
    bool permutateClauses = false;
    bool permutateVars = false;
    string commandlineParams;
    bool noExtendedMonomial = false;
    bool linearizeLinearizeable = false;
    bool propagateFacts = true; ///<Propagate facts at the ANF level

    MTRand mtrand{0x1234};
    Variables vars;

    MonoStack* get_free_monoStack();
    void return_monoStack(MonoStack* monoStack);

    /// A fixed "random" state makes the next problem the same, e.g. to learn clauses about it
    void set_fixed_state_init(const uint state);
    uint get_fixed_state() const;
    uint random_state_init(MTRand& mtrand2); ///<The fixed state if set, random otherwise

private:
    stack<MonoStack*> monoStackStack;
    bool fixed_state_init = false;
    uint fixed_state_init_state = 0;
};

extern RunConfig conf;

#endif
