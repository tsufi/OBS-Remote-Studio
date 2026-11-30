#include "../src/scene_follow.hpp"
#include <cassert>
#include <string>
#include <iostream>

int main(){
    using S=std::string;
    remote_scene::Follow<S> follow;
    assert(follow.observe("","Game","")=="Game"); // initial connection
    assert(follow.observe("Inspect","Game","")=="Inspect"); // unchanged poll
    assert(follow.observe("Inspect","BRB","")=="BRB"); // program switch (macro or broadcaster)
    assert(follow.observe("BRB","BRB","")=="BRB");
    assert(follow.observe("Inspect","BRB","Preview")=="Preview"); // studio enabled
    assert(follow.observe("Inspect","BRB","Preview")=="Inspect"); // unchanged studio poll
    assert(follow.observe("Inspect","Game","Preview")=="Game"); // program-only macro in studio
    assert(follow.observe("Game","Game","Next")=="Next"); // preview-only macro
    assert(follow.observe("Next","Next","Game")=="Game"); // transition/swap: preview wins
    assert(follow.observe("Game","Next","")=="Next"); // studio disabled
    assert(follow.observe("Inspect","Next","")=="Inspect"); // no forced selection
    assert(follow.observe("Inspect","","")=="Inspect"); // missing scene names
    follow.reset();
    assert(follow.observe("Inspect","Next","")=="Next"); // reconnect
    std::cout << "13 scene-follow assertions passed\n";
}
