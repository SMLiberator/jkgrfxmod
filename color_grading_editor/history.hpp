#pragma once
#include "grading.hpp"
#include <cstdint>
#include <vector>
#include <utility>
#include <string>
namespace grading {
// History stores small editable settings, never copies of large LUT volumes.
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
        if(actions.size()>256){actions.erase(actions.begin());--cursor;}
    }
    // Saving or reloading changes a document's base, making old edits
    // invalid for that document only. Other LUTs retain their histories.
    void forget(uint64_t id){
        for(size_t i=actions.size();i>0;--i)if(actions[i-1].id==id){
            if(i-1<cursor)--cursor;
            actions.erase(actions.begin()+i-1);
        }
    }
};
}
