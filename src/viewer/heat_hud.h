#pragma once
#include "viewer/frame.h"
#include "viewer/window.h"
namespace printsdf {
void draw(Window&, const Frame&, float x, float y, double fps, const std::string& notice = {},
          const std::string& path = {});
}