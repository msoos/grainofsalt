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
#include <iterator>
#include <iostream>

using std::cout;
using std::endl;

static CipherDesc the_cipher;
const CipherDesc& cpd = the_cipher;

void load_cipher(const string& path)
{
    CipherDesc& c = the_cipher;
    c.file = read_cipher_file(path);
    c.sr_size = c.file.sr_size;
    c.sr_num = c.sr_size.size();
    c.filter_num = c.file.filters;
    c.init_clock = c.file.init_clock;
    c.linearizable_sr_during_init = c.file.linearizable_sr_during_init;
    c.linearizable_sr_during_norm = c.file.linearizable_sr_during_norm;
    c.tweakable = c.file.tweakable;
    c.one_out = c.file.one_out;
    c.zero_out = c.file.zero_out;

    cout << "Shift register sizes : ";
    copy(c.sr_size.begin(), c.sr_size.end(), std::ostream_iterator<uint>(cout, ","));
    cout << endl;
    cout << "Linearizable SRs during init : ";
    copy(c.linearizable_sr_during_init.begin(), c.linearizable_sr_during_init.end(), std::ostream_iterator<uint>(cout, ","));
    cout << endl;
    cout << "Linearizable SRs during normal operation : ";
    copy(c.linearizable_sr_during_norm.begin(), c.linearizable_sr_during_norm.end(), std::ostream_iterator<uint>(cout, ","));
    cout << endl;
    cout << "No. filters : " << c.filter_num << endl;
    cout << "Init clock : " << c.init_clock << endl;
    for (const auto& [name, positions] : {std::pair{"Tweakable", &c.tweakable}, {"One out", &c.one_out}, {"Zero out", &c.zero_out}})
        for (uint i = 0; i < c.sr_num; i++) if (!(*positions)[i].empty()) {
            cout << name << " : -> SR" << i << ":";
            copy((*positions)[i].begin(), (*positions)[i].end(), std::ostream_iterator<uint>(cout, ","));
            cout << endl;
        }
}
