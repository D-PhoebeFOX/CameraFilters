#pragma once
struct CFControl82 {
    char key[96], label[160], options[24][96];
    float value,lo,hi,initial;
    unsigned kind,count;
    int enabled,reset;
};
using CFControls82=int(*)(unsigned,CFControl82*,int);
