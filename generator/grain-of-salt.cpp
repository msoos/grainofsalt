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

#include "assert.h"
#include "string.h"
#include <boost/lexical_cast.hpp>
#include <iomanip>
#include <algorithm>
#include <iterator>

#include "grain-of-salt.h"
#include "debug.h"
#include "output_maker.h"
#include "timer.h"
#include "defines.h"
#include "debug.h"
#include "equationholder.h"
#include "equationstosat.h"
#include "cipher.h"
#include "limits.h"
#include "runconfig.h"
#include "solverattrib.h"
#include "filereader.h"

using std::map;
using std::vector;
using std::pair;
using boost::lexical_cast;
using std::cout;
using std::endl;

GrainOfSalt::GrainOfSalt(const uint _num_help_bits) :
        cnfNum(0)
        , num_help_bits(_num_help_bits)
{
    pick_help_bits();
    randomize_tweak();
}

void GrainOfSalt::pick_help_bits()
{
    uint cumulated_sr_size = 0;
    uint cumulated_free_sr_positions = 0;
    for (uint i = 0; i < cpd.sr_num; i++) {
        cumulated_sr_size += cpd.sr_size[i];
        assert(cpd.sr_size[i] >= cpd.tweakable[i].size() + cpd.one_out[i].size() + cpd.zero_out[i].size());
        cumulated_free_sr_positions += cpd.sr_size[i] - cpd.tweakable[i].size() - cpd.one_out[i].size() - cpd.zero_out[i].size();
    }

    if (num_help_bits > cumulated_sr_size)
        throw("The cumulated size of all SRs is smaller than the number of help bits you gave, " + lexical_cast<string>(num_help_bits) +" !");
    if (conf.init_clock > 0 && num_help_bits > cumulated_free_sr_positions)
        throw("The cumulated size of all SRs minus tweakable+one_out+zero_out positions is only " + lexical_cast<string>(cumulated_free_sr_positions) + ", but you gave " + lexical_cast<string>(num_help_bits) + " help bits! Give fewer with --probBits, or --init no.");

    help_bits.clear();
    while (help_bits.size() < num_help_bits) {
        //TODO this is biased (impossible_position SRs get less). But at least it doesn't hang :O
        uint i = conf.mtrand.randInt(cpd.sr_num-1);
        uint var = conf.mtrand.randInt(cpd.sr_size[i] - 1) + conf.sr_shift[i];
        DataElement toadd(sr_type, i, var);
        if (find(help_bits.begin(), help_bits.end(), toadd) != help_bits.end())
            continue;
        if (conf.init_clock > 0 && var_in_impossible_position(toadd))
            continue;
        help_bits.push_back(toadd);
    }

    if (conf.verbose) {
        cout << "guesses :";
        copy(help_bits.begin(), help_bits.end(),
             std::ostream_iterator<DataElement>(cout, ","));
        cout << endl;
    }

    assert(cpd.sr_num > 0);
    uint shift = conf.sr_shift[0];
    if (conf.mixed_shifts) for (uint i = 0; i < cpd.sr_num; i++)
            if (conf.sr_shift[i] != shift) throw("Since there were mixed shifts, the shifts must all be the same. This is a bit of an over-reaction, as not all need to be the same, only the mixed ones. To check for only those is a TODO");
}

bool GrainOfSalt::var_in_impossible_position(const DataElement& v) const
{
    assert(conf.init_clock > 0);
    const uint sr = v.which_of_type;
    for (const auto* positions : {&cpd.tweakable[sr], &cpd.one_out[sr], &cpd.zero_out[sr]})
        if (find(positions->begin(), positions->end(), v.index) != positions->end())
            return true;
    return false;
}

void GrainOfSalt::randomize_tweak()
{
    tweak.resize(cpd.sr_num);
    for (uint i = 0; i < cpd.sr_num; i++) {
        tweak[i].resize(cpd.sr_size[i]);
        for (uint i2 = 0; i2 < cpd.sr_size[i]; i2++)
            tweak[i][i2] = conf.mtrand.randInt(1);
    }
}

void GrainOfSalt::speed_test(const uint test_number)
{
    for (uint test_no = 0; test_no < test_number; test_no++) {
        cout << "Test number: " << test_no << endl;

        randomize_tweak();
        pick_help_bits();
        SolverAttrib solverAttrib;
        EquationHolder eqHolder;

	random_test(solverAttrib, eqHolder, conf.mtrand);
        
        conf.vars.clear_internal_vars();
    }
}

double GrainOfSalt::debug(const uint num)
{
    double cumulated_solver_time = 0;
    for (uint test_no = 0; test_no < num; test_no++) {
        cout << "-----" << endl << "Test number: " << test_no << endl;

        randomize_tweak();
       
        vector<vector<bool> > sr_state = generate_random_state(conf.random_state_init(conf.mtrand));
        map<DataElement, bool> given_data;
        vector<vector<bool> > filter_state = Cipher::calculate_filters_and_states(sr_state, dataHolder);
        for (uint i = 0; i < conf.no_ciphers; i++) {
            Cipher::output_for_input(i, sr_state, filter_state, dataHolder, given_data);
        }
        
        add_tweakable_to_given_data(given_data);
        
        if (conf.verbose)
            print_outputs_and_states(given_data, sr_state, filter_state);

        EquationHolder eqHolder;
        for (const auto& v : help_bits) switch (v.type) {
        case sr_type:
            given_data[v] = sr_state[v.which_of_type][v.index];
            break;
        default:
            assert(false);
        }

        add_given_data(given_data, eqHolder);

        SolverAttrib solverAttrib;
        if (one_test(solverAttrib, eqHolder, given_data))
            write_state_files(given_data, sr_state, true, eqHolder, solverAttrib);
        
        /*if (printed_file) {
            fs::path filename = SolverAttrib::get_satfile_dir();
            filename /= cnf_filename(given_data) + ".output";
            ofstream file;
            file.open(filename.string().c_str());
            for (uint i = 0; i < cpd.sr_num; i++)
                check_found_state(file, solverAttrib, eqHolder, sr_state[i], i);
            file.close();
            
            fs::path filename2 = SolverAttrib::get_satfile_dir();
            filename2 /= cnf_filename(given_data) + ".cnf";
            string toexec;
            toexec += "./cryptominisat \"";
            toexec += filename2.string();
            toexec += "\" > output.out";
            std::cout << "executing :" << toexec << std::endl;
            system(toexec.c_str());
            
            vector<lbool> output = readOutput("output.out");
            for (uint i = 0; i < cpd.sr_num; i++)
                check_found_state2(output, solverAttrib, eqHolder, sr_state[i], i);
            std::cout << "All states have been checked and are OK!" << std::endl;
        }*/
        
        conf.vars.clear_internal_vars();
    }
    return cumulated_solver_time;
}

bool GrainOfSalt::random_test(SolverAttrib& solverAttrib, EquationHolder& eqHolder, MTRand& mtrand)
{
    map<DataElement, bool> given_data;
    vector<vector<bool> > sr_state = generate_random_state(conf.random_state_init(mtrand));
    vector<vector<bool> > filter_state = Cipher::calculate_filters_and_states(sr_state, dataHolder);
    for (uint i = 0; i < conf.no_ciphers; i++)
        Cipher::output_for_input(i, sr_state, filter_state, dataHolder, given_data);

    add_tweakable_to_given_data(given_data);

    bool good_guess = true;
    for (const auto& v : help_bits) {
        assert(v.type == sr_type);
        bool toguess = mtrand.randInt(1);
        if (sr_state[v.which_of_type][v.index] != toguess)
            good_guess = false;
        given_data[v] = toguess;
    }

    add_given_data(given_data, eqHolder);

    bool printed_file = one_test(solverAttrib, eqHolder, given_data);

    if (printed_file)
        write_state_files(given_data, sr_state, good_guess, eqHolder, solverAttrib);
    
    return printed_file;
}

bool GrainOfSalt::one_test(SolverAttrib& solverAttrib, EquationHolder& eqHolder, const map<DataElement, bool>& given_data)
{
    if (conf.verbose) {
        cout << "outputs        : " << conf.outputs << endl;
        cout << "init_clock     : " << conf.init_clock << endl;
        for (uint i = 0; i < cpd.sr_num; i++)
            cout << "SR" << i << " shift: " << conf.sr_shift[i] << endl;
        for (uint i = 0; i < cpd.sr_num; i++) {
            uint guessed = 0;
            for (const auto& v : help_bits)
            if (v.which_of_type == i) guessed++;
            cout << "SR" << i << " help bits: " << guessed << "/" << cpd.sr_size[i];
            if (( !cpd.one_out[i].empty()
                    || !cpd.zero_out[i].empty()
                    || !cpd.tweakable[i].empty()
                )
                    && conf.init_clock > 0
               ) {
                cout << " (";
                if (!cpd.one_out[i].empty())
                    cout << " 1-ed out:" << cpd.one_out[i].size() << ",";
                if (!cpd.zero_out[i].empty())
                    cout << " 0-ed out:" << cpd.zero_out[i].size() << ",";
                if (!cpd.tweakable[i].empty())
                    cout << " tweaked:" << cpd.tweakable[i].size();
                cout << " )";
            }
            cout << endl;
        }
    }

    double eq_making_time = cpuTime();
    if (conf.verbose) cout << "Generating eqs..." << std::flush;

    OutputMaker output_maker(dataHolder);
    for (uint time = 0; time < conf.init_clock; time++) {
        for (uint i = 0; i < cpd.sr_num; i++)
            output_maker.generate(eqHolder, time, DataElement(sr_type, i, std::numeric_limits<unsigned int>::max()));
        for (uint i = 0; i < cpd.filter_num; i++)
            output_maker.generate(eqHolder, time, DataElement(filter_type, i, std::numeric_limits<unsigned int>::max()));
    }

    for (uint time = conf.init_clock; time < conf.init_clock + conf.outputs; time++) {
        for (uint i = 0; i < cpd.sr_num; i++)
            output_maker.generate(eqHolder, time, DataElement(sr_type, i, std::numeric_limits<unsigned int>::max()));
        for (uint i = 0; i < cpd.filter_num; i++)
            output_maker.generate(eqHolder, time, DataElement(filter_type, i, std::numeric_limits<unsigned int>::max()));
        for (uint i = 0; i < conf.no_ciphers; i++)
            output_maker.generate(eqHolder, time, DataElement(output_type, i, std::numeric_limits<unsigned int>::max()));
    }

    if (conf.verbose)
        cout << "Done (time: " << cpuTime() - eq_making_time << "s)" << endl;

    //double cpu_time = cpuTime();
    lbool ret = l_Undef;
    if (conf.propagateFacts) ret &= eqHolder.eliminate_trivial_and_mono_equations();
    if (ret == l_False && conf.verbose)
        cout << "ANF propagation found a contradiction: CNF will be UNSAT" << endl;
    
    if (conf.linearizeLinearizeable) eqHolder.linearize_linearizable();
    eqHolder.simplify_equations();
    eqHolder.remove_unneeded();
    if (conf.print_stats) eqHolder.print_equations();

    cnfNum++;
    vector<uint> show;
    for (uint i = 0; i < cpd.sr_num; i++) {
        const vector<uint> v = state_vars(eqHolder, i);
        show.insert(show.end(), v.begin(), v.end());
    }
    std::sort(show.begin(), show.end());
    show.erase(std::unique(show.begin(), show.end()), show.end());

    if (conf.writeANF) {
        const string path = out_base(given_data) + ".anf";
        SolverAttrib::create_dir_of(path);
        eqHolder.print_anf(path, show);
        std::cout << "File output: " << path << std::endl;
    }

    EquationsToSat eqToSat(eqHolder.get_equations(), solverAttrib);
    eqToSat.convert();
    if (conf.writeCNF)
        solverAttrib.print_satfile(out_base(given_data) + ".cnf", eqHolder.get_same_vars(), show);
    return true;
}

void GrainOfSalt::add_given_data(const map<DataElement, bool>& given_data, EquationHolder& eqHolder) const
{
    for (const auto& g : given_data) {
        eqHolder.add_eq(
            DataElement(help_type, g.first.which_of_type, std::numeric_limits<unsigned int>::max())
            , Monomial(conf.vars.get_array_var(g.first), false)
            , new Polynomial(g.second)
        );
    }
}

vector<vector<bool> > GrainOfSalt::generate_random_state(const uint state_init) const
{
    MTRand mtrand(state_init);
    
    vector<vector<bool> > sr_state(cpd.sr_num);
    for (uint i = 0; i < cpd.sr_num; i++)
        for (uint i2 = 0; i2 < cpd.sr_size[i]; i2++)
            sr_state[i].push_back(mtrand.randInt(1));

    if (conf.init_clock > 0) {
        for (uint i = 0; i < cpd.sr_num; i++) {
            for (const auto& var : cpd.zero_out[i])
                sr_state[i][var] = 0;
            for (const auto& var : cpd.one_out[i])
                sr_state[i][var] = 1;
            for (const auto& var : cpd.tweakable[i])
                sr_state[i][var] = tweak[i][var];
        }
    }

    for (uint i = 0; i < cpd.sr_num; i++)
        assert(sr_state[i].size() == cpd.sr_size[i]);

    return sr_state;
}

void GrainOfSalt::check_found_state2(const vector<lbool>& output, const SolverAttrib& solverAttrib, const EquationHolder& eqHolder, const vector<bool>& hex_state, const uint sr) const
{
    //lbool good = l_True;
    for (uint i = conf.sr_shift[sr]; i < cpd.sr_size[sr] + conf.sr_shift[sr]; i++) {
        uint var = conf.vars.get_array_var(sr_type, sr, i);
        if (eqHolder.get_same_vars().find(var) != eqHolder.get_same_vars().end())
            var = eqHolder.get_same_vars().find(var)->second;
        assert(output.size() > solverAttrib.get_mixed_var(var));
        lbool should_be = hex_state[i] ? l_True : l_False;
        if (output[solverAttrib.get_mixed_var(var)] != should_be) {
            std::cout << "The content of sr[" << sr <<"][" << i << "] is incorrect!!!" << std::endl;
            std::cout << "expected: " << should_be.getBool() << std::endl;
            std::cout << "got: ";
            if (output[solverAttrib.get_mixed_var(var)].isUndef())
                std::cout << "UNDEF" << std::endl;
            else {
                if (output[solverAttrib.get_mixed_var(var)].getBool())
                    std::cout << "TRUE" << std::endl;
                else
                    std::cout << "FALSE" << std::endl;
            }
            exit(-1);
        }
    }
}

void GrainOfSalt::write_state_files(const map<DataElement, bool>& given_data, const vector<vector<bool> >& sr_state,
                                    const bool good_guess, const EquationHolder& eqHolder, const SolverAttrib& solverAttrib) const
{
    const string base = out_base(given_data);
    if (conf.writeCNF)
        write_state_file(base + ".output", sr_state, good_guess, eqHolder,
                         [&](uint v) { return solverAttrib.get_mixed_var(v) + 1; });
    if (conf.writeANF)
        write_state_file(base + ".anf.output", sr_state, good_guess, eqHolder, [](uint v) { return v; });
}

vector<uint> GrainOfSalt::state_vars(const EquationHolder& eqHolder, const uint sr) const
{
    vector<uint> ret;
    for (uint i = conf.sr_shift[sr]; i < cpd.sr_size[sr] + conf.sr_shift[sr]; i++) {
        const uint var = conf.vars.get_array_var(sr_type, sr, i);
        const map<uint, uint>::const_iterator it = eqHolder.get_same_vars().find(var);
        ret.push_back(it == eqHolder.get_same_vars().end() ? var : it->second);
    }
    return ret;
}

void GrainOfSalt::write_state_file(const string& filename, const vector<vector<bool> >& sr_state, const bool good_guess, const EquationHolder& eqHolder, const std::function<uint(uint)>& var_map) const
{
    ofstream file(filename.c_str());
    if (!good_guess) {
        file << "UNSAT" << endl;
        return;
    }
    for (uint sr = 0; sr < cpd.sr_num; sr++) {
        const vector<uint> vars = state_vars(eqHolder, sr);
        for (uint i = 0; i < vars.size(); i++)
            file << var_map(vars[i]) << "\t" << std::boolalpha << sr_state[sr][conf.sr_shift[sr] + i] << endl;
    }
}

vector<bool> GrainOfSalt::get_output(const uint which, const map<DataElement, bool>& given_data) const
{
    vector<bool> output;
    uint i = 0;
    while (given_data.find(DataElement(output_type, which, i)) != given_data.end())
        output.push_back(given_data.find(DataElement(output_type, which, i++))->second);
    return output;
}

void GrainOfSalt::add_tweakable_to_given_data(map<DataElement, bool>& given_data) const
{
    if (conf.init_clock > 0) for (uint i = 0; i < cpd.sr_num; i++) {
        for (const auto& state : cpd.one_out[i])
            given_data[DataElement(sr_type, i, state)] = true;

        for (const auto& state : cpd.zero_out[i])
            given_data[DataElement(sr_type, i, state)] = false;

        for (const auto& state : cpd.tweakable[i])
            given_data[DataElement(sr_type, i, state)] = tweak[i][state];
    }
}

vector<lbool> GrainOfSalt::readOutput(const string filename)
{
    vector<lbool> solved;
    
    FILE * in = fopen(filename.c_str(), "rb");
    if (in == NULL) {
        cout << "ERROR! Could not open file: " << filename << std::endl;
        exit(1);
    }
    
    parse_DIMACS(in, solved);
    
    fclose(in);
    return solved;
}

void GrainOfSalt::print_outputs_and_states(const map<DataElement, bool>& given_data, const vector<vector<bool> >& sr_state, const vector<vector<bool> >& filter_state) const {
    cout << std::endl;
    for (uint i = 0; i < conf.no_ciphers; i++) {
        cout << "Output" << i << " in hex: 0x" << Debug::hexify(get_output(i, given_data)) << endl;
        cout << "Output" << i  << " in bits: " << Debug::printbits(get_output(i, given_data)) << endl;
    }
    
    cout << std::endl;
    for (uint i = 0; i < cpd.sr_num; i++) {
        cout << "Full SR" << i  << " in hex: 0x" <<  Debug::hexify(sr_state[i]) << endl;
        cout << "Full SR" << i  << " in bit: " << Debug::printbits(sr_state[i]) << endl;
    }
    
    cout << std::endl;
    for (uint i = 0; i < cpd.filter_num; i++) {
        cout << "Full filter" << i  << " in hex: 0x" <<  Debug::hexify(filter_state[i]) << endl;
        cout << "Full filter" << i  << " in bit: " << Debug::printbits(filter_state[i]) << endl;
    }
    cout << std::endl;
}

string GrainOfSalt::cnf_filename(const map<DataElement, bool>& given_data) const
{
    stringstream name;
    name << cpd.file.name << "-" << help_bits.size() << "-" << conf.outputs << "-";
    for (uint i = 0; i < cpd.sr_num; i++) {
        name << conf.sr_shift[i];
        if (i != cpd.sr_num-1) name << "s";
    }
    name << "-";
    
    for (uint i = 0; i < conf.no_ciphers; ) {
        name << "0x" << Debug::hexify(get_output(i, given_data));
        i++;
        if (i < conf.no_ciphers)
            name << "-";
    }
    name << "-" <<  cnfNum; 
    
    return name.str();
}

string GrainOfSalt::out_base(const map<DataElement, bool>& given_data) const
{
    if (conf.outName.empty())
        return (SolverAttrib::get_satfile_dir() / cnf_filename(given_data)).string();
    return fs::absolute(conf.outName + "-" + std::to_string(cnfNum)).string();
}
