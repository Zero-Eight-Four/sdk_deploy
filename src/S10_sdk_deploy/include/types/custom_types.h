#pragma once

#include "common_types.h"
#include "robot_enums.h"
#include <climits>
#include <unistd.h>

namespace types{
    inline std::string GetAbsPath(){
        char buffer[PATH_MAX];
        if(getcwd(buffer, sizeof(buffer)) != NULL){
            return std::string(buffer);
        }
        return "";
    }
};
