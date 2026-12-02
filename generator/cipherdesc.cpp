/***************************************************************************
 *   Copyright (C) 2007-2011 by Mate SOOS   *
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
#include "cipherdesc.h"
#include "defines.h"
#include "string.h"
#include <stdio.h>
#include <iterator>
#include <iostream>
#include <boost/lexical_cast.hpp>
#include <filesystem>

#include "mystack.h"
#include "monomial.h"
#include "polynomial.h"

using boost::lexical_cast;
using std::cout;
using std::endl;

CipherDesc cpd;

CipherDesc::CipherDesc() :
        outputs(0)
        , mixed_shifts(false)
        , noExtendedMonomial(false)
        , verbose(false)
        , linearizeLinearizeable(false)
        , mtrand(0x1234)
        , print_stats (false)
        , permutateClauses(false)
        , permutateVars(false)
        , propagateFacts(true)
        , cnfDir("satfiles")
        , writeCNF(true)
        , writeANF(false)
        , fixed_state_init(false)
{
}

MonoStack* CipherDesc::get_free_monoStack()
{
    //boost::mutex::scoped_lock scoped_lock(monoStackStack_mutex);
    if (monoStackStack.empty()) {
        return new MonoStack;
    }

    MonoStack* tmp = monoStackStack.top();
    monoStackStack.pop();

    return tmp;
}

void CipherDesc::return_monoStack(MonoStack* monoStack)
{
    //boost::mutex::scoped_lock scoped_lock(monoStackStack_mutex);
    monoStackStack.push(monoStack);
}

void CipherDesc::load(const string& path)
{
    file = read_cipher_file(path);
    vars.full_reset();
    sr_size = file.sr_size;
    sr_num = sr_size.size();
    filter_num = file.filters;
    init_clock = file.init_clock;
    linearizable_sr_during_init = file.linearizable_sr_during_init;
    linearizable_sr_during_norm = file.linearizable_sr_during_norm;
    tweakable = file.tweakable;
    one_out = file.one_out;
    zero_out = file.zero_out;
    sr_shift.assign(sr_num, 0);
    mixed_shifts = false;
    no_ciphers = 1;

    cout << "Shift register sizes : ";
    copy(sr_size.begin(), sr_size.end(), std::ostream_iterator<uint>(cout, ","));
    cout << endl;
    cout << "Linearizable SRs during init : ";
    copy(linearizable_sr_during_init.begin(), linearizable_sr_during_init.end(), std::ostream_iterator<uint>(cout, ","));
    cout << endl;
    cout << "Linearizable SRs during normal operation : ";
    copy(linearizable_sr_during_norm.begin(), linearizable_sr_during_norm.end(), std::ostream_iterator<uint>(cout, ","));
    cout << endl;
    cout << "No. filters : " << filter_num << endl;
    cout << "Init clock : " << init_clock << endl;
    for (const auto& [name, positions] : {std::pair{"Tweakable", &tweakable}, {"One out", &one_out}, {"Zero out", &zero_out}})
        for (uint i = 0; i < sr_num; i++) if (!(*positions)[i].empty()) {
            cout << name << " : -> SR" << i << ":";
            copy((*positions)[i].begin(), (*positions)[i].end(), std::ostream_iterator<uint>(cout, ","));
            cout << endl;
        }
}

void CipherDesc::reserve_vars()
{
    assert(outputs != 0);
    for (uint i = 0; i < sr_num; i++)
        vars.reserve_array(sr_type, i, sr_size[i] + init_clock + outputs );
    for (uint i = 0; i < filter_num; i++)
        vars.reserve_array(filter_type, i, init_clock + outputs);
    for (uint i = 0; i < no_ciphers; i++)
        vars.reserve_array(output_type, i, outputs);
}

void CipherDesc::set_shift(uint which_sr, uint to_what)
{
    assert(which_sr < cpd.sr_num);
    if (to_what >= cpd.init_clock + cpd.outputs)
        throw("The shift of SR" + lexical_cast<string>(which_sr) + " (" + lexical_cast<string>(to_what)
              + ") must be smaller than init_clock + outputs (" + lexical_cast<string>(cpd.init_clock)
              + " + " + lexical_cast<string>(cpd.outputs) + ")");
    if (cpd.init_clock > 0 && !cpd.tweakable[which_sr].empty() && to_what > 0)
        throw("If an SR is tweakable, and init_clock>0, it cannot be shifted. This is not really a limitation, since if something can be tweaked, this should be taken advantage of. You shifted SR" + lexical_cast<string>(which_sr) + " by " + lexical_cast<string>(to_what) + ". Set its shift to 0 or set init_clock to 0");

    sr_shift[which_sr] = to_what;
}

const uint CipherDesc::random_state_init(MTRand& mtrand2)
{
    if (!fixed_state_init)
        return mtrand2.randInt();
    else
        return fixed_state_init_state;
}

const uint CipherDesc::get_fixed_state() const
{
    assert(fixed_state_init);
    return fixed_state_init_state;
}

void CipherDesc::set_fixed_state_init(const uint state)
{
    fixed_state_init = true;
    fixed_state_init_state = state;
}
