#ifndef CIPHERFILE_H
#define CIPHERFILE_H

#include <optional>
#include <sys/types.h>
#include <string>
#include <vector>

using std::string;
using std::vector;

struct CipherVar
{
    bool filter; ///<fX if true, srX-N otherwise
    uint which;
    uint index; ///<0 for filters
};

struct CipherFunction
{
    vector<vector<CipherVar> > monomials; ///<XOR of ANDs
    bool inverted = false; ///<XOR-ed with the constant 1
};

// A cipher description as read from one .cipher file. Errors are thrown as string, with file:line.
struct CipherFile
{
    string name; ///<The file's stem, used in generated file names
    string label;
    vector<uint> sr_size;
    uint filters = 0;
    uint init_clock = 0;
    vector<uint> linearizable_sr_during_init;
    vector<uint> linearizable_sr_during_norm;
    vector<vector<uint> > tweakable; ///<Per SR
    vector<vector<uint> > one_out; ///<Per SR
    vector<vector<uint> > zero_out; ///<Per SR

    std::optional<uint> default_outputs;
    std::optional<uint> default_karnaugh;
    std::optional<uint> default_help_bits;
    std::optional<bool> default_init;

    CipherFunction output;
    vector<CipherFunction> filter; ///<f0, f1, ...
    vector<CipherFunction> feedback; ///<Per SR
    vector<CipherFunction> feedback_init; ///<Per SR, empty unless init_clock > 0
};

CipherFile read_cipher_file(const string& path);

#endif
