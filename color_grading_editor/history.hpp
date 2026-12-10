#pragma once
#include "grading.hpp"
#include <cstdint>
#include <vector>
#include <utility>
#include <string>
#include <unordered_set>
namespace grading {
// History shares immutable base LUTs; ordinary edits never copy volumes.
// A deleted entry stays in the working set under its stable ID; the UI owns
// the reversible on-disk rename and only advances history after it succeeds.
struct Action {
    enum class Kind { edit, deletion, creation, rename };
    Kind kind=Kind::edit;
    uint64_t id=0;
    EditState before,after;
    std::string oldName,newName;
};
class History {
    std::vector<Action> actions;
    size_t cursor=0;
    // Limit retained historical volumes, counting each shared base once.
    static constexpr size_t baseBudget=128U*1024U*1024U;
    size_t retainedBytes()const{
        std::unordered_set<jkgm::color_lut_data const*> seen;
        size_t bytes=0;
        for(auto const& a:actions)for(auto const* s:{&a.before,&a.after})
            if(s->base&&seen.insert(s->base.get()).second)
                bytes+=s->base->rgba.size()*sizeof(uint16_t);
        return bytes;
    }
public:
    bool canUndo()const{return cursor!=0;}
    bool canRedo()const{return cursor<actions.size();}
    Action const& undoAction()const{return actions.at(cursor-1);}
    Action const& redoAction()const{return actions.at(cursor);}
    void didUndo(){if(canUndo())--cursor;}
    void didRedo(){if(canRedo())++cursor;}
    void push(Action a,bool coalesce=false){
        bool const atEnd=cursor==actions.size();
        actions.erase(actions.begin()+cursor,actions.end());
        if(coalesce&&atEnd&&cursor&&a.kind==Action::Kind::edit&&
           actions.back().kind==a.kind&&actions.back().id==a.id){
            actions.back().after=std::move(a.after);return;
        }
        actions.push_back(std::move(a));++cursor;
        while(actions.size()>1&&(actions.size()>256||retainedBytes()>baseBudget)){
            actions.erase(actions.begin());--cursor;
        }
    }
    // A new saved checkpoint invalidates old dirty flags for this document.
    // Other LUTs retain their histories.
    void forget(uint64_t id){
        for(size_t i=actions.size();i>0;--i)if(actions[i-1].id==id){
            if(i-1<cursor)--cursor;
            actions.erase(actions.begin()+i-1);
        }
    }
};
}
