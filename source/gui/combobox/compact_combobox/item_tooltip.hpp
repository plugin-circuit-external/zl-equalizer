// Copyright (C) 2026 - zsliu98
// This file is part of ZLEqualizer
//
// ZLEqualizer is free software: you can redistribute it and/or modify it under the terms of the GNU Affero General Public License Version 3 as published by the Free Software Foundation.
//
// ZLEqualizer is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public License for more details.
//
// You should have received a copy of the GNU Affero General Public License along with ZLEqualizer. If not, see <https://www.gnu.org/licenses/>.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace zlgui::combobox {
    /**
     * set the tooltip of a menu item
     * JUCE itself has no tooltips for menu items. With ZLEQUALIZER_STOCK_JUCE, a component, which looks like the item, shows it
     */
    inline void setItemTooltip(juce::PopupMenu::Item& item, const juce::String& tooltip) {
#if ZLEQUALIZER_STOCK_JUCE
        class TooltipItem final : public juce::PopupMenu::CustomComponent,
                                  public juce::SettableTooltipClient {
        public:
            explicit TooltipItem(const juce::String& tooltip_text) {
                setTooltip(tooltip_text);
            }

            void getIdealSize(int& ideal_width, int& ideal_height) override {
                const auto* i = getItem();
                getLookAndFeel().getIdealPopupMenuItemSize(i != nullptr ? i->text : juce::String{}, false, -1,
                                                           ideal_width, ideal_height);
            }

            void paint(juce::Graphics& g) override {
                if (const auto* i = getItem()) {
                    getLookAndFeel().drawPopupMenuItem(g, getLocalBounds(), false, i->isEnabled, isItemHighlighted(),
                                                       i->isTicked, false, i->text, {}, i->image.get(), nullptr);
                }
            }
        };
        if (tooltip.isNotEmpty()) {
            item.customComponent = new TooltipItem(tooltip);
        }
#else
        item.tooltipText = tooltip;
#endif
    }
}
