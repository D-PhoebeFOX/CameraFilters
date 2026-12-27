// Bound mask reuse to at most two generated frames and 40 ms.
struct CoverageHistory {
    unsigned remaining=0;
    unsigned long long last=0;
    bool advance(bool active,bool fresh,unsigned long long now){
        if(!active){remaining=0;return false;}
        if(fresh){last=now;remaining=2;return true;}
        if(!remaining || now-last>40){remaining=0;return false;}
        --remaining;
        return true;
    }
};
