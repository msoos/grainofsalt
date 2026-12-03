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

#include "assert.h"
#include <boost/lexical_cast.hpp>
#include <algorithm>
#include <iostream>
#include <map>

#include "data_holder.h"
#include "debug.h"
#include "runconfig.h"

using boost::lexical_cast;
using std::make_pair;
using std::cout;
using std::endl;

//#define DEBUG

static FunctionData to_function_data(const CipherFunction& func)
{
    FunctionData data;
    data.inverted = func.inverted;
    for (const auto& mono : func.monomials) {
        list<DataElement> elems;
        for (const auto& v : mono)
            elems.push_back(DataElement(v.filter ? filter_type : sr_type, v.which, v.index));
        data.functiondata.push_back(elems);
    }
    data.functiondata.sort();
    return data;
}

static vector<FunctionData> to_function_data(const vector<CipherFunction>& funcs)
{
    vector<FunctionData> out;
    for (const auto& f : funcs) out.push_back(to_function_data(f));
    return out;
}

FuncDataHolder::FuncDataHolder()
{
    const CipherFile& f = cpd.file;
    sr_feedback_data = to_function_data(f.feedback);
    if (conf.init_clock > 0) sr_feedback_data_init = to_function_data(f.feedback_init);
    filter_data = to_function_data(f.filter);
    output_data.assign(conf.no_ciphers, to_function_data(f.output));

    if (conf.verbose) {
        for (uint i = 0; i < cpd.sr_num; i++) {
            cout << "sr" << i << " feedback: " << sr_feedback_data[i] << endl;
            if (conf.init_clock > 0) cout << "sr" << i << " feedback_init: " << sr_feedback_data_init[i] << endl;
        }
        for (uint i = 0; i < cpd.filter_num; i++) cout << "f" << i << ": " << filter_data[i] << endl;
        cout << "output: " << output_data[0] << endl;
    }

    calculate_sr_feedback_reversed_s(sr_feedback_data, sr_feedback_data_reversed);
    if (conf.init_clock > 0)
        calculate_sr_feedback_reversed_s(sr_feedback_data_init, sr_feedback_data_reversed_init);
}

void FuncDataHolder::calculate_sr_feedback_reversed_s(const vector<FunctionData>& normal, vector<FunctionData>& reversed)
{
    reversed.resize(cpd.sr_num);

    for (uint i = 0; i < cpd.sr_num; i++) {
        cout << "Reversing (init?) feedback for sr" << i << endl;
        if (normal[i].functiondata.empty()) {
            reversed[i] = normal[i];
            continue;
        }
        
        map<const uint, DataElement* const> changeable;
        FunctionData tmp(normal[i]);
        for (auto& l : tmp.functiondata) {
            if (l.size() > 1) continue;
            DataElement& d = *l.begin();
            if (d.type == sr_type && d.index == 0)
                changeable.insert(make_pair(d.which_of_type,&d));
        }
        uint assign_to;
        if (changeable.find(i) == changeable.end()) {
            if (changeable.empty())
                throw("Feedback function cannot be reversed, not even in mixed mode!");

            DataElement& d = *changeable.begin()->second;
            d.index = cpd.sr_size[i];
            d.which_of_type = i;
            conf.mixed_shifts = true;
            assign_to = changeable.begin()->first;
        } else {
            map<const uint, DataElement* const>::iterator it = changeable.find(i);
            DataElement& d = *it->second;
            d.index = cpd.sr_size[i];
            assign_to = i;
        }
        assert(assign_to < cpd.sr_num);

        cout << "-->assigning to feedback SR" << i << " the reverse for feeback SR" << assign_to << endl;
        if (!reversed[assign_to].functiondata.empty())
            throw("Some problem with the automatic feedback function reversing. Probably the mixed-up assigns don't form a cross!");
        reversed[assign_to] = tmp;
    }

    if (conf.mixed_shifts) for (uint i = 0; i < cpd.sr_num; i++) {
            assert(!reversed[i].functiondata.empty());
#ifdef DEBUG
            cout << "-------------" << endl <<"normal[" << i << "]  :" << sr_feedback_data[i] << endl;
            cout << "-------------" << endl <<"reversed[" << i << "]:" << sr_feedback_data_reversed[i] << endl << endl;
#endif
        }
}

ostream& operator << (ostream& os, const FunctionData& data)
{
    typedef list<list<DataElement> >::const_iterator DataElementIterConst;

    for (DataElementIterConst it = data.functiondata.begin(); it != data.functiondata.end();) {
        os << *it;
        it++;
        if (it != data.functiondata.end()) os << " + ";
    }
    if (data.inverted)
        os << " + true";

    return os;
}
