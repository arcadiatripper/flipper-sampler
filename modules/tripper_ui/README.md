# tripper ui

Shared, plugin-independent parts for tripper plugins (JUCE). Copy this folder (or add it as a submodule) and
add the `.cpp` files to the target.

| File | What |
|---|---|
| `tripper_Presets.*` | `PresetManager`: factory starting points + user preset files (XML) |
| `tripper_History.*` | `History`: undo / redo from parameter gestures (host automation is ignored); `ABCompare`: A/B slots |
| `tripper_Toolbar.*` | `Toolbar`: `[undo][redo] [A\|B][copy] [◀ preset ▶]` strip; `HelpOverlay`: "?" explanations |

Minimal use:

```cpp
// processor
juce::AudioProcessorValueTreeState apvts;
tripper::PresetManager presets { apvts, { "tripper", "myplugin", "mypluginpreset", { { "default", {} } } } };
tripper::History history { *this };          // after the parameters exist
tripper::ABCompare ab { history };
// setStateInformation(): after replaceState() call presets.restoreAfterStateLoad();

// editor
tripper::Toolbar toolbar { proc.presets, proc.history, proc.ab, [] { return myStyle(); }, &lookAndFeel };
```

Colours and fonts come from the plugin through `tripper::Style`, so the strip follows each plugin's skin.
