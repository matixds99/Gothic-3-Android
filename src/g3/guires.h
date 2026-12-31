#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// The windows of the interface (gui.pak: resources/g3.gui.res, "data/gui/resources/g3.gui.res" in Engine.dll): an XML text
// (cp1252, with bare '&'), <dialogs> with the views and pages and, inside them, their controls. A window has
// GUI.Window.Placement="left,top,right,bottom" (a control's relative to its dialog). See docs/formats.md, tools/guires.py.
namespace g3 {

struct GuiWindow {
  std::string tag;                                             // window, image, item ...
  std::vector<std::pair<std::string,std::string>> attrs;       // as written
  int   parent = -1;                                           // index in the list, -1: the root
  bool  placed = false;
  float rect[4] = {};                                          // left, top, right, bottom
  const std::string* attr(const std::string& name) const;
  };

// all elements in the order of the file; anything not understood is skipped
std::vector<GuiWindow> loadGuiWindows(const std::vector<uint8_t>& data);

// The places of numbered controls of one dialog. The name of the attribute that holds the number of a control is not
// known from the DLLs (GUI.dll reads the file), so it is found: the dialog and the attribute under which most of the
// wanted numbers stand (decimal or 0x hex), at least minFound of them.
struct GuiControls {
  int         dialog = -1;                                     // index of the dialog in the list
  std::string idAttr;                                          // the attribute with the numbers
  std::vector<int> window;                                     // for each wanted number: its element, -1 not found
  int         found = 0;
  };
GuiControls findGuiControls(const std::vector<GuiWindow>& all, const std::vector<int>& ids, int minFound);

// The same by words: the dialog in which most of the words (lower case; any of the words of an entry) are held by an
// attribute of a placed control - its name or its picture
GuiControls findGuiControlsByWord(const std::vector<GuiWindow>& all, const std::vector<std::vector<std::string>>& words,
                                  int minFound);
}
