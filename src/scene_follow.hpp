#pragma once

namespace remote_scene {
// Choose a scene only when a confirmed remote scene changes. Unchanged polls
// must preserve manual inspection. Preview changes win if both change in Studio
// Mode; a program-only switch still follows the program scene.
template<class Name> struct Follow {
    Name program, preview;
    Name observe(const Name &selected, const Name &nextProgram, const Name &nextPreview) {
        Name desired=selected;
        if(nextPreview!=Name{} && nextPreview!=preview) desired=nextPreview;
        else if(nextProgram!=Name{} && (nextProgram!=program || (nextPreview==Name{} && preview!=Name{}))) desired=nextProgram;
        program=nextProgram;
        preview=nextPreview;
        return desired;
    }
    void reset(){program=Name{};preview=Name{};}
};
}
