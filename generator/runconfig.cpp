#include "runconfig.h"
#include <cassert>
#include <boost/lexical_cast.hpp>

#include "mystack.h"

using boost::lexical_cast;

RunConfig conf;

MonoStack* RunConfig::get_free_monoStack()
{
    if (monoStackStack.empty()) return new MonoStack;
    MonoStack* tmp = monoStackStack.top();
    monoStackStack.pop();
    return tmp;
}

void RunConfig::return_monoStack(MonoStack* monoStack)
{
    monoStackStack.push(monoStack);
}

// Reserved with the cipher's init_clock even with --init no, keeping the variable numbering.
void RunConfig::reserve_vars()
{
    assert(outputs != 0);
    sr_shift.assign(cpd.sr_num, 0);
    for (uint i = 0; i < cpd.sr_num; i++)
        vars.reserve_array(sr_type, i, cpd.sr_size[i] + cpd.init_clock + outputs);
    for (uint i = 0; i < cpd.filter_num; i++)
        vars.reserve_array(filter_type, i, cpd.init_clock + outputs);
    for (uint i = 0; i < no_ciphers; i++)
        vars.reserve_array(output_type, i, outputs);
}

void RunConfig::set_shift(uint which_sr, uint to_what)
{
    assert(which_sr < cpd.sr_num);
    if (to_what >= init_clock + outputs)
        throw("The shift of SR" + lexical_cast<string>(which_sr) + " (" + lexical_cast<string>(to_what)
              + ") must be smaller than init_clock + outputs (" + lexical_cast<string>(init_clock)
              + " + " + lexical_cast<string>(outputs) + ")");
    if (init_clock > 0 && !cpd.tweakable[which_sr].empty() && to_what > 0)
        throw("If an SR is tweakable, and init_clock>0, it cannot be shifted. This is not really a limitation, since if something can be tweaked, this should be taken advantage of. You shifted SR" + lexical_cast<string>(which_sr) + " by " + lexical_cast<string>(to_what) + ". Set its shift to 0 or set init_clock to 0");
    sr_shift[which_sr] = to_what;
}

uint RunConfig::random_state_init(MTRand& mtrand2)
{
    return fixed_state_init ? fixed_state_init_state : mtrand2.randInt();
}

uint RunConfig::get_fixed_state() const
{
    assert(fixed_state_init);
    return fixed_state_init_state;
}

void RunConfig::set_fixed_state_init(const uint state)
{
    fixed_state_init = true;
    fixed_state_init_state = state;
}
