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
#ifndef CIPHERDESC_H
#define CIPHERDESC_H

#include <sys/types.h>
#include <vector>
#include <string>

#include "cipherfile.h"

using std::vector;
using std::string;

/// The cipher as described by its .cipher file. Read-only after load_cipher(); run settings are in RunConfig.
struct CipherDesc
{
    CipherFile file;
    uint sr_num = 0;
    uint filter_num = 0;
    uint init_clock = 0; ///<The cipher's; the run's (0 with --init no) is conf.init_clock

    vector<uint> sr_size;
    vector<vector<uint> > zero_out; ///<Per SR, only active if init_clock > 0
    vector<vector<uint> > one_out; ///<Per SR, only active if init_clock > 0
    vector<vector<uint> > tweakable; ///<Per SR, i.e. the IV, only active if init_clock > 0
    vector<uint> linearizable_sr_during_init;
    vector<uint> linearizable_sr_during_norm;
};

extern const CipherDesc& cpd;
void load_cipher(const string& path);

#endif
