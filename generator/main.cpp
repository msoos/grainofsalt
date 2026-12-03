/***************************************************************************
 *   Copyright (C) 2007-2011 by Mate Soos *
 *   soos.mate@gmail.com   *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/

#include <cstdlib>
#include <algorithm>
#include <math.h>
#include <fstream>
#include <charconv>
#include <sstream>
#include "argparse.hpp"

#include "grain-of-salt.h"
#include "extendedmonomial.h"
#include "string.h"
#include "defines.h"
#include <gmp.h>
#include "runconfig.h"
#include "equationstosat.h"
#include "time.h"
#include "solverattrib.h"
#include "GitSHA1.h"

using std::cout;
using std::endl;

/**
\author Mate Soos
\mainpage Grain-of-salt an automated stream-cipher problem generator
*/

template<class T> static T parse_opt(const std::string& s) {
    if constexpr (std::is_same_v<T, std::string>) {
        return s;
    } else if constexpr (std::is_integral_v<T>) {
        T val{};
        auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val);
        if (ec == std::errc::result_out_of_range) throw std::invalid_argument("integer out of range: " + s);
        if (ec != std::errc{}) throw std::invalid_argument("not an integer: " + s);
        if (ptr != s.data() + s.size()) throw std::invalid_argument("trailing characters in integer: " + s);
        return val;
    } else {
        static_assert(sizeof(T) == 0, "parse_opt: unsupported option type");
    }
}

argparse::ArgumentParser program("grainofsalt", get_version_tag(), argparse::default_arguments::help);

template<typename T>
void add_arg(const char* name, T& var, const char* hhelp) {
    program.add_argument(name)
        .action([&var](const std::string& a) { var = parse_opt<T>(a); })
        .help(hhelp);
}
void myflag(const char* name, int& var, const char* hhelp) {
    program.add_argument(name)
        .action([&var](const auto&) { var = 1; })
        .flag()
        .help(hhelp);
}

int main(int argc, char *argv[])
{
    string crypto, init_opt, base_shift, format, outname;
    uint outputs = 0, num = 1;
    uint karnaugh = 0, xorcut = 7, prob_bits = 0, seed = 0;
    int noextmonomials = 0, xorclauses = 0, debug = 0, stats = 0, verbose = 0, linearize = 0;
    int permutate_vars = 0, permutate_clauses = 0, nopropagate = 0;
    const string cnfdir_help = "Put generated CNF files into this directory. By default, it is '" + conf.cnfDir + "'";

    add_arg("--crypto", crypto, "the cipher to simulate: a .cipher description file");
    add_arg("--outputs", outputs, "set number of output bits produced. Default is the cipher file's [defaults] outputs");
    add_arg("--karnaugh", karnaugh, "set number of monomials after which karnaugh-table is not used (for pure XOR-s it is never used). Default is the cipher file's [defaults] karnaugh, or 0, i.e. karnaugh is not used");
    add_arg("--xorcut", xorcut, "set maximum length after which the XOR is cut into at least 2 pieces, 3 to 16. Default is 7");
    myflag("--noextmonomials", noextmonomials, "if set, extended monomials will not be used");
    add_arg("--init", init_opt, "possible values: yes/no. Controls whether the initialisation phase of the ciphers are activated. Default is the cipher file's [defaults] init, or yes");
    add_arg("--base-shift", base_shift, "Controls the base shifting. Can only be used to control the reference state variables");
    add_arg("--probBits", prob_bits, "Set this many reference state variables randomly. Default is the cipher file's [defaults] help_bits, or 0");
    myflag("--xorclauses", xorclauses, "Use XOR clauses as per CryptoMiniSat (xors will not be cut)");
    add_arg("--seed", seed, "Seed can be given to generate different CNFs with different runs of the executable. Default is 0");
    myflag("--debug", debug, "If set, all CNF-s will be Satisfiable, since the help bits given will all be correct");
    add_arg("--num", num, "The number of problem instances to generate. Default is 1");
    myflag("--stats", stats, "Print statistics to directory 'stats'");
    myflag("--verbose", verbose, "Print verbose messages. E.g. functions used, bits set, etc.");
    add_arg("--cnfDir", conf.cnfDir, cnfdir_help.c_str());
    add_arg("--outname", outname, "Write the files of instance n to OUTNAME-n.cnf, OUTNAME-n.output etc. instead of names made from the parameters");
    add_arg("--format", format, "cnf, anf or both. 'anf' writes Bosphorus-format ANF (X.anf), with the state in X.anf.output. Default is cnf");
    myflag("--linearize", linearize, "If set, linearizeable shift registers will be linearized, i.e. its feedback function will be calculated from the same set of reference state bits. Default is not to do this.");
    myflag("--permutateVars", permutate_vars, "If set, variables will be permutated in the generated CNF");
    myflag("--permutateClauses", permutate_clauses, "If set, clauses will be permutated in teh generated CNF(s)");
    myflag("--nopropagate", nopropagate, "If set, facts will not be propagated at the ANF level. Expect slower solving.");

    program.add_argument("--version")
        .action([](const auto&) {
            cout << "Grain of Salt " << get_version_tag() << endl
                 << "SHA1: " << get_version_sha1() << endl;
            exit(EXIT_SUCCESS);
        })
        .flag()
        .help("Print the version and the git hash it was built from, then exit");

    for (int i = 0; i < argc; i++) {
        conf.commandlineParams += string(argv[i]);
        if (i+1 != argc) conf.commandlineParams += " ";
    }

    try {
        program.parse_args(argc, argv);
    } catch (const std::exception& err) {
        cout << err.what() << endl << "Please give '--help' to get help" << endl;
        return 1;
    }
    if (program.is_used("--help")) {
        cout << "Generates CNF/ANF problems from stream ciphers" << endl << endl
             << "grainofsalt --crypto FILE.cipher [options]" << endl << endl
             << program << endl;
        return 0;
    }

    uint bits_of_help = 0;
    uint howmany = 1;
    bool speed_test = true;

    try {
        if (!program.is_used("--crypto")) {
            cout << "Option --crypto FILE must be set!" << endl;
            return 1;
        }
        cout << "Loading cipher from '" << crypto << "'" << endl;
        load_cipher(crypto);
        conf.init_clock = cpd.init_clock;

        if (program.is_used("--outputs")) {
            conf.outputs = outputs;
        } else if (cpd.file.default_outputs) {
            conf.outputs = *cpd.file.default_outputs;
        } else {
            cout << "Number of outputs was not set, and the cipher file has no default. Set it with --outputs NUM. Exiting" << endl;
            return 1;
        }
        if (conf.outputs == 0) {
            cout << "Number of outputs must be positive" << endl;
            return 1;
        }
        cout << "Number of outputs set to " << conf.outputs << endl;

        conf.max_karnaugh_table = program.is_used("--karnaugh") ? karnaugh : cpd.file.default_karnaugh.value_or(0);
        if (conf.max_karnaugh_table > 16) {
            cout << "Karnaugh limit " << conf.max_karnaugh_table << " is too large: at most 16 (its table has 2^N rows)" << endl;
            return 1;
        }
        cout << "Cut-off for karnaugh-table optimisation: " << conf.max_karnaugh_table << endl;

        conf.noExtendedMonomial = noextmonomials;
        cout << (noextmonomials ? "Extended monomials not used" : "Extended monomials used") << endl;

        if (xorcut < 3 || xorcut > 16) {
            cout << "--xorcut must be between 3 and 16 (a cut XOR of N variables needs 2^(N-1) clauses)" << endl;
            return 1;
        }
        conf.xor_cut_len = xorcut;
        cout << "xor-cut set at:" << conf.xor_cut_len << endl;

        conf.reserve_vars();

        if (!program.is_used("--init") && cpd.file.default_init)
            init_opt = *cpd.file.default_init ? "yes" : "no";
        if (!init_opt.empty()) {
            if (init_opt == "yes") {
                cout << "Initialisation clock set to " << conf.init_clock  << ", the default given in the crypto function's description" << endl;
            } else if (init_opt == "no") {
                conf.init_clock = 0;
                cout << "Initialisation disabled. The full state is the unknown" << endl;
            } else {
                cout << "Wrong option at --init=yes/no" << endl;
                return 1;
            }
        }

        if (program.is_used("--base-shift")) {
            vector<uint> base_shifts;
            std::stringstream ss(base_shift);
            string item;
            try {
                while (std::getline(ss, item, ','))
                    base_shifts.push_back(parse_opt<uint>(item));
            } catch (const std::exception&) {
                cout << "Cannot parse 'base-shift' option " << base_shift << "'. It should be comma-delimited" << endl;
                exit(-1);
            }
            if (base_shifts.size() != cpd.sr_num) {
                cout << "option 'base-shift' must contain exactly as many values (comma-delimited) as there are shift registers" << endl;
                cout << "You gave " << base_shifts.size() << " values, but there are " << cpd.sr_num << " shift registers" << endl;
                exit(-1);
            }
            try {
                for (uint i = 0; i < cpd.sr_num; i++) {
                    cout << "Setting base shift of sr" << i << " to " << base_shifts[i] << endl;
                    conf.set_shift(i, base_shifts[i]);
                }
            } catch(string s) {
                cout << "Error:" << s << endl;
                return 1;
            }
        } else {
            cout << "No base shifting is used -- all of them are 0 base-shifted" << endl;
        }

        conf.linearizeLinearizeable = linearize;
        std::cout << (linearize ? "Linearizing" : "Not linearizing") << " linearizeable feedback functions" << endl;

        if (stats) {
            conf.print_stats = true;
            cout << "Statistics will be printed to the 'stats' directory." << endl
            << "-> Only one problem's stats can be printed, so you should set 'num' to 1" << endl
            << "-> Otherwise, only the last problem's stats will be printed" << endl;
        } else {
            cout << "Statistics not printed." << endl;
        }

        if (permutate_vars) {
            conf.permutateVars = true;
            cout << "Variables will be permutated in the outputted CNF" << endl;
        }

        if (permutate_clauses) {
            conf.permutateClauses = true;
            cout << "Clauses will be permutated in the outputted CNF" << endl;
        }

        bits_of_help = program.is_used("--probBits") ? prob_bits : cpd.file.default_help_bits.value_or(0);
        if (bits_of_help > 0)
            cout << "Help bits given: " << bits_of_help << endl;
        else
            cout << "No help bits given (--probBits), which will probably mean an impossibly difficult solving" << endl;

        SolverAttrib::use_xor_clauses = xorclauses;
        if (xorclauses) {
            cout << "Using XOR clauses in CNF. Beware, this CNF will not work with anything other than CryptoMiniSat." << endl;
        } else {
            cout << "Outputting normal CNF, without XOR-clause addition of CryptoMiniSat" << endl;
        }

        conf.mtrand.seed((long unsigned)seed);
        cout << "Seed is " << seed << endl;

        if (program.is_used("--cnfDir")) {
            cout << "Putting generated files into " << conf.cnfDir << endl;
        } else {
            cout << "Explicit directory name not given for CNF files. Using default " << conf.cnfDir << endl;
        }

        conf.outName = outname;

        if (program.is_used("--format")) {
            if (format != "cnf" && format != "anf" && format != "both") {
                cout << "Option --format must be cnf, anf or both" << endl;
                return 1;
            }
            conf.writeCNF = (format != "anf");
            conf.writeANF = (format != "cnf");
        }

        if (debug) {
            cout << "Using debug mode: all problems will be Satisfiable, as the given help bits will all be correct" << endl;
            speed_test = false;
        } else {
            cout << "Giving randomly set help bits: unless the number of given help bits is very low, expect the generated problem(s) to be UNSAT" << endl;
        }

        conf.verbose = verbose;
        std::cout << "Verbosity set to " << std::boolalpha << conf.verbose << endl;

        howmany = num;
        cout << "Generating " << howmany << " problem instances" << endl;

        if (nopropagate) {
            conf.propagateFacts = false;
            std::cout << "Facts will NOT be propagated at the ANF level. This should lead to slower solving." << std::endl;
        }

    } catch (string s) {
        cout << "Error:" << s << endl;
        return 1;
    } catch (const char* s) {
        cout << "Error:" << s << endl;
        return 1;
    }
    
    //conf.set_fixed_state_init(556); // select distinct clause from learnts, run_set where run_set.ID = learnts.run_set_id and output = "e282674b82af4e" order by length(clause) limit 20;

    try {
        ExtendedMonomial::init_temps();
        Polynomial::init_temps();
        EquationsToSat::init_temps();
        
        GrainOfSalt grain(bits_of_help);
        if (speed_test) {
            grain.speed_test(howmany);
        } else {
            grain.debug(howmany);
        }
        std::cout << "Outputted " << howmany << " problem(s) to " << (conf.outName.empty() ? conf.cnfDir : conf.outName + "-*") << endl;
    } catch (string s) {
        cout << "Error:" << s << endl;
        return 1;
    } catch (const char* s) {
        cout << "Error:" << s << endl;
        return 1;
    }

    return 0;
}
