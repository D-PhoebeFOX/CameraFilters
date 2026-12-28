#pragma once
// Experimental native path only. A package must opt a specific module build in.
namespace cfx::display52 {
enum class State { Missing, Off, Waiting, Linear, PQ, Unsupported, Error };
struct Controls {
    bool enabled=false,autoUi=false;
    float ev=0,contrast=1,saturation=1,strength=0,edge=0,white=203,bottom=0;
};
bool hasUiRules();
bool uiCaptured();
void attach();
State status();
Controls values();
void publish(Controls v,bool persist);
void refreshLut();
}
