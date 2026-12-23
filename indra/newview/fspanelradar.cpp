/**
 * @file fspanelradar.cpp
 * @brief Firestorm radar panel implementation
 *
 * $LicenseInfo:firstyear=2013&license=viewerlgpl$
 * Copyright (c) 2013 Ansariel Hiller @ Second Life
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * The Phoenix Firestorm Project, Inc., 1831 Oakwood Drive, Fairmont, Minnesota 56031-3225 USA
 * http://www.firestormviewer.org
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "fspanelradar.h"

// libs
#include "llfiltereditor.h"
#include "lluictrlfactory.h"
#include "llmenubutton.h"
#include "lltoggleablemenu.h"

// newview
#include "fscommon.h"
#include "fsradarmenu.h"
#include "llavataractions.h"
#include "llcallingcard.h"
#include "llnetmap.h"
#include "llpanelblockedlist.h"
#include "llviewercontrol.h"        // for gSavedSettings
#include "llviewermenu.h"           // for gMenuHolder
#include "rlvactions.h"
#include "rlvhandler.h"


/**
 * Update buttons on changes in our friend relations (STORM-557).
 */
class FSButtonsUpdater : public FSRadar::Updater, public LLFriendObserver
{
public:
    FSButtonsUpdater(callback_t cb)
    :   FSRadar::Updater(cb)
    {
        LLAvatarTracker::instance().addObserver(this);
    }

    ~FSButtonsUpdater() override
    {
        LLAvatarTracker::instance().removeObserver(this);
    }

    void changed(U32) override
    {
        update();
    }
};


//=============================================================================

static LLPanelInjector<FSPanelRadar> t_fs_panel_radar("fs_panel_radar");

FSPanelRadar::FSPanelRadar()
    :   LLPanel(),
        mRadarGearButton(nullptr),
        mOptionsButton(nullptr),
        mMiniMap(nullptr),
        mFilterSubString(LLStringUtil::null),
        mFilterSubStringOrig(LLStringUtil::null),
        mRadarList(nullptr),
        mVisibleCheckFunction(),
        mUpdateSignalConnection(),
        mFSRadarColumnConfigConnection(),
        mLastResizeDelta(0)
{
    mButtonsUpdater = std::make_unique<FSButtonsUpdater>(boost::bind(&FSPanelRadar::updateButtons, this));
    mCommitCallbackRegistrar.add("Radar.AddFriend", boost::bind(&FSPanelRadar::onAddFriendButtonClicked,    this));
    mCommitCallbackRegistrar.add("Radar.Gear",      boost::bind(&FSPanelRadar::onGearButtonClicked,         this, _1));

    mColumnBits["name"] = 1;
    mColumnBits["voice_level"] = 2;
    mColumnBits["in_region"] = 4;
    mColumnBits["typing_status"] = 8;
    mColumnBits["sitting_status"] = 16;
    mColumnBits["flags"] = 32;
    mColumnBits["age"] = 64;
    mColumnBits["seen"] = 128;
    mColumnBits["range"] = 256;
    mColumnBits["has_notes"] = 512;
}

FSPanelRadar::~FSPanelRadar()
{
    if (mUpdateSignalConnection.connected())
    {
        mUpdateSignalConnection.disconnect();
    }

    if (mFSRadarColumnConfigConnection.connected())
    {
        mFSRadarColumnConfigConnection.disconnect();
    }

    if (mOptionsMenuHandle.get())
        mOptionsMenuHandle.get()->die();
}

bool FSPanelRadar::postBuild()
{
    mRadarList = getChild<FSRadarListCtrl>("radar_list");
    mRadarList->setFilterColumn(0);
    mRadarList->setContextMenu(&FSFloaterRadarMenu::gFSRadarMenu);
    mRadarList->setDoubleClickCallback(boost::bind(&FSPanelRadar::onRadarListDoubleClicked, this));
    mRadarList->setCommitCallback(boost::bind(&FSPanelRadar::onRadarListCommitted, this));

    mMiniMap = getChild<LLNetMap>("Net Map");
    mAddFriendButton = getChild<LLButton>("add_friend_btn");

    mFilterEditor = getChild<LLFilterEditor>("nearby_filter_input");
    mFilterEditor->setCommitCallback(boost::bind(&FSPanelRadar::onFilterEdit, this, _2));

    // Create menus.
    LLUICtrl::CommitCallbackRegistry::ScopedRegistrar registrar;
    LLUICtrl::EnableCallbackRegistry::ScopedRegistrar enable_registrar;

    registrar.add("Radar.Option.Action",    boost::bind(&FSPanelRadar::onOptionsMenuItemClicked, this, _2));
    registrar.add("Radar.NameFmt",          boost::bind(&FSRadar::onRadarNameFmtClicked, _2));
    registrar.add("Radar.ReportTo",         boost::bind(&FSRadar::onRadarReportToClicked, _2));
    registrar.add("Radar.ToggleColumn",     boost::bind(&FSPanelRadar::onColumnVisibilityChecked, this, _2));

    enable_registrar.add("Radar.NameFmtCheck",  boost::bind(&FSRadar::radarNameFmtCheck, _2));
    enable_registrar.add("Radar.ReportToCheck", boost::bind(&FSRadar::radarReportToCheck, _2));
    enable_registrar.add("Radar.EnableColumn",  boost::bind(&FSPanelRadar::onEnableColumnVisibilityChecked, this, _2));

    mRadarGearButton = getChild<LLButton>("gear_btn");
    mOptionsButton = getChild<LLMenuButton>("options_btn");

    if (LLToggleableMenu* options_menu = LLUICtrlFactory::getInstance()->createFromFile<LLToggleableMenu>("menu_fs_radar_options.xml", gMenuHolder, LLViewerMenuHolderGL::child_registry_t::instance()); options_menu)
    {
        mOptionsMenuHandle = options_menu->getHandle();
        mOptionsButton->setMenu(options_menu, LLMenuButton::MP_BOTTOM_LEFT);
    }

    mFSRadarColumnConfigConnection = gSavedSettings.getControl("FSRadarColumnConfig")->getSignal()->connect(boost::bind(&FSPanelRadar::onColumnDisplayModeChanged, this));
    onColumnDisplayModeChanged();

    // Register for radar updates
    mUpdateSignalConnection = FSRadar::getInstance()->setUpdateCallback(boost::bind(&FSPanelRadar::updateList, this, _1, _2));

    // call this method in case some list is empty and buttons can be in inconsistent state
    updateButtons();

    return true;
}

bool FSPanelRadar::handleKeyHere(KEY key, MASK mask)
{
    if (FSCommon::isFilterEditorKeyCombo(key, mask))
    {
        mFilterEditor->setFocus(true);
        return true;
    }

    return LLPanel::handleKeyHere(key, mask);
}

void FSPanelRadar::updateButtons()
{
    LLUUID selected_id;

    uuid_vec_t selected_uuids;
    getCurrentItemIDs(selected_uuids);

    bool item_selected = (selected_uuids.size() == 1);

    // Check whether selected avatar is our friend.
    bool is_friend = true;
    if (item_selected)
    {
        selected_id = selected_uuids.front();
        is_friend = LLAvatarTracker::instance().getBuddyInfo(selected_id) != nullptr;
    }
    mAddFriendButton->setEnabled(!is_friend && !gRlvHandler.hasBehaviour(RLV_BHVR_SHOWNAMES));
    mRadarGearButton->setEnabled(selected_uuids.size() > 0 && !gRlvHandler.hasBehaviour(RLV_BHVR_SHOWNAMES));
}

LLUUID FSPanelRadar::getCurrentItemID() const
{
    if (LLScrollListItem* item = mRadarList->getFirstSelected(); item)
    {
        return item->getUUID();
    }

    return LLUUID::null;
}

void FSPanelRadar::getCurrentItemIDs(uuid_vec_t& selected_uuids) const
{
    for (auto selected_item : mRadarList->getAllSelected())
    {
        selected_uuids.emplace_back(selected_item->getUUID());
    }
}

void FSPanelRadar::onFilterEdit(const std::string& search_string)
{
    mFilterSubStringOrig = search_string;
    LLStringUtil::trimHead(mFilterSubStringOrig);
    // Searches are case-insensitive
    std::string search_upper = mFilterSubStringOrig;
    LLStringUtil::toUpper(search_upper);

    if (mFilterSubString == search_upper)
    {
        return;
    }

    mFilterSubString = search_upper;

    // Apply new filter.
    mRadarList->setFilterString(mFilterSubStringOrig);
}

void FSPanelRadar::onRadarListDoubleClicked()
{
    LLScrollListItem* item = mRadarList->getFirstSelected();
    if (!item)
    {
        return;
    }

    LLUUID clicked_id = item->getUUID();
    std::string name = item->getColumn(mRadarList->getColumn("name")->mIndex)->getValue().asString();

    FSRadar::getInstance()->zoomAvatar(clicked_id, name);
}

void FSPanelRadar::onRadarListCommitted()
{
    if (LLUUID sVal = mRadarList->getSelectedValue().asUUID(); sVal.notNull())
    {
        mMiniMap->setSelected({ sVal });
    }

    updateButtons();
    mChangeSignal();
}

void FSPanelRadar::onAddFriendButtonClicked()
{
    if (LLUUID id = getCurrentItemID(); id.notNull())
    {
        LLAvatarActions::requestFriendshipDialog(id);
    }
}

void FSPanelRadar::onOptionsMenuItemClicked(const LLSD& userdata)
{
    std::string chosen_item = userdata.asString();

    if (chosen_item == "panel_block_list_sidetray")
    {
        LLPanelBlockedList::showPanelAndSelect();
    }
}

void FSPanelRadar::onGearButtonClicked(LLUICtrl* btn)
{
    uuid_vec_t selected_uuids;
    getCurrentItemIDs(selected_uuids);
    // Spawn at bottom left corner of the button.
    FSFloaterRadarMenu::gFSRadarMenu.show(btn, selected_uuids, 0, 0);
}

void FSPanelRadar::requestUpdate()
{
    std::vector<LLSD> entries;
    LLSD stats;
    FSRadar::getInstance()->getCurrentData(entries, stats);
    updateList(entries, stats);
}

void FSPanelRadar::updateList(const std::vector<LLSD>& entries, const LLSD& stats)
{
    if (mVisibleCheckFunction && !mVisibleCheckFunction())
    {
        return;
    }

    static const std::string flagsColumnType = getString("FlagsColumnType");
    static const std::string flagsColumnValues [3] = { getString("FlagsColumnValue_0"), getString("FlagsColumnValue_1"), getString("FlagsColumnValue_2") };
    static const std::string notesColumnIcon = getString("NotesColumnIcon");
    static const std::string sittingColumnIcon = getString("SittingColumnIcon");
    static const std::string typingColumnIcon = getString("TypingColumnIcon");

    // Store current scroll position
    S32 lastScroll = mRadarList->getScrollPos();

    // Update list
    mRadarList->setCommentText(RlvActions::canShowNearbyAgents() ? LLStringUtil::null : RlvStrings::getString("blocked_nearby"));

    if (entries.empty())
    {
        if (!mRadarRowMap.empty() || !mRadarList->isEmpty())
        {
            mRadarRowMap.clear();
            mRadarList->clearRows();
        }
    }
    else
    {
        if (mRadarList->isEmpty() && !mRadarRowMap.empty())
        {
            mRadarRowMap.clear();
        }
        const S32 nameColumnIndex = mRadarList->getColumn("name")->mIndex;
        const S32 voiceLevelColumnIndex = mRadarList->getColumn("voice_level")->mIndex;
        const S32 inRegionColumnIndex = mRadarList->getColumn("in_region")->mIndex;
        const S32 typingColumnIndex = mRadarList->getColumn("typing_status")->mIndex;
        const S32 sittingColumnIndex = mRadarList->getColumn("sitting_status")->mIndex;
        const S32 flagsColumnIndex = mRadarList->getColumn("flags")->mIndex;
        const S32 notesColumnIndex = mRadarList->getColumn("has_notes")->mIndex;
        const S32 ageColumnIndex = mRadarList->getColumn("age")->mIndex;
        const S32 seenColumnIndex = mRadarList->getColumn("seen")->mIndex;
        const S32 rangeColumnIndex = mRadarList->getColumn("range")->mIndex;
        const S32 seenSortColumnIndex = mRadarList->getColumn("seen_sort")->mIndex;

        mRadarList->setSuspendLayout(true);

        std::unordered_set<LLUUID> seen_ids;
        seen_ids.reserve(entries.size());
        bool filter_dirty = false;

        for (const auto& avdata : entries)
        {
            constexpr char default_font[] = "SANSSERIF";
            constexpr char tabnum_font[] = "Tabnum";

            const LLSD& entry = avdata["entry"];
            const LLSD& options = avdata["options"];
            const LLUUID av_id = entry["id"].asUUID();
            seen_ids.insert(av_id);

            const std::string av_name = entry["name"].asString();
            const std::string seen_str = entry["seen"].asString();
            const std::string range_str = entry["range"].asString();
            const std::string age_str = entry["age"].asString();
            const std::string notes_str = entry["notes"].asString();
            const bool has_notes = entry["notes"].asBoolean();
            const std::string in_region_icon = entry["on_parcel"].asBoolean()
                ? "avatar_on_parcel"
                : (entry["in_region"].asBoolean() ? "avatar_in_region" : "");
            const std::string& typing_icon = entry["typing"].asBoolean() ? typingColumnIcon : LLStringUtil::null;
            const std::string& sitting_icon = entry["sitting"].asBoolean() ? sittingColumnIcon : LLStringUtil::null;
            const std::string& notes_icon = has_notes ? notesColumnIcon : LLStringUtil::null;
            const std::string seen_sort_str = seen_str + "_" + av_name;

            LLScrollListItem* row = nullptr;
            auto existing_it = mRadarRowMap.find(av_id);
            if (existing_it != mRadarRowMap.end())
            {
                row = existing_it->second;
                LLScrollListCell* name_cell = row->getColumn(nameColumnIndex);
                if (name_cell->getValue().asString() != av_name)
                {
                    name_cell->setValue(av_name);
                    row->invalidateFilterCache();
                    filter_dirty = true;
                }
                row->getColumn(inRegionColumnIndex)->setValue(in_region_icon);
                row->getColumn(typingColumnIndex)->setValue(typing_icon);
                row->getColumn(sittingColumnIndex)->setValue(sitting_icon);
                LLScrollListCell* notes_cell = row->getColumn(notesColumnIndex);
                notes_cell->setValue(notes_icon);
                notes_cell->setToolTip(notes_str);
                row->getColumn(ageColumnIndex)->setValue(age_str);
                row->getColumn(seenColumnIndex)->setValue(seen_str);
                row->getColumn(rangeColumnIndex)->setValue(range_str);
                row->getColumn(seenSortColumnIndex)->setValue(seen_sort_str);
            }
            else
            {
                LLSD row_data;
                row_data["value"] = av_id;
                row_data["columns"][0]["column"] = "name";
                row_data["columns"][0]["value"] = av_name;
                row_data["columns"][0]["font"] = default_font;

                row_data["columns"][1]["column"] = "voice_level";
                row_data["columns"][1]["type"] = "icon";
                row_data["columns"][1]["value"] = "";
                row_data["columns"][1]["font"] = default_font;

                row_data["columns"][2]["column"] = "in_region";
                row_data["columns"][2]["type"] = "icon";
                row_data["columns"][2]["value"] = in_region_icon;

                row_data["columns"][3]["column"] = "typing_status";
                row_data["columns"][3]["type"] = "icon";
                row_data["columns"][3]["value"] = typing_icon;

                row_data["columns"][4]["column"] = "sitting_status";
                row_data["columns"][4]["type"] = "icon";
                row_data["columns"][4]["value"] = sitting_icon;

                row_data["columns"][5]["column"] = "flags";
                row_data["columns"][5]["type"] = flagsColumnType;

                row_data["columns"][6]["column"] = "has_notes";
                row_data["columns"][6]["type"] = "icon";
                row_data["columns"][6]["value"] = notes_icon;
                row_data["columns"][6]["tool_tip"] = notes_str;

                row_data["columns"][7]["column"] = "age";
                row_data["columns"][7]["value"] = age_str;
                row_data["columns"][7]["halign"] = "right";
                row_data["columns"][7]["font"] = default_font;

                row_data["columns"][8]["column"] = "seen";
                row_data["columns"][8]["value"] = seen_str;
                row_data["columns"][8]["halign"] = "right";
                row_data["columns"][8]["font"] = tabnum_font;

                row_data["columns"][9]["column"] = "range";
                row_data["columns"][9]["value"] = range_str;
                row_data["columns"][9]["halign"] = "right";
                row_data["columns"][9]["font"] = tabnum_font;

                row_data["columns"][10]["column"] = "seen_sort";
                row_data["columns"][10]["value"] = seen_sort_str;

                row = mRadarList->addElement(row_data);
                if (row)
                {
                    mRadarRowMap[av_id] = row;
                }
            }

            if (row)
            {
                LLScrollListText* radarRangeCell = static_cast<LLScrollListText*>(row->getColumn(rangeColumnIndex));
                radarRangeCell->setColor(LLColor4(options["range_color"]));
                radarRangeCell->setFontStyle(options["range_style"].asInteger());

                LLScrollListText* radarNameCell = static_cast<LLScrollListText*>(row->getColumn(nameColumnIndex));
                radarNameCell->setFontStyle(options["name_style"].asInteger());
                if (options.has("name_color"))
                {
                    radarNameCell->setColor(LLColor4(options["name_color"]));
                }
                else
                {
                    radarNameCell->setUseColor(false);
                }

                LLScrollListCell* voiceLevelCell = row->getColumn(voiceLevelColumnIndex);
                if (entry.has("voice_level_icon"))
                {
                    voiceLevelCell->setValue(entry["voice_level_icon"].asString());
                }
                else
                {
                    voiceLevelCell->setValue(LLStringUtil::null);
                }

                LLScrollListCell* flagsCell = row->getColumn(flagsColumnIndex);
                if (entry.has("flags"))
                {
                    const S32 flag_idx = entry["flags"].asInteger();
                    if (flag_idx >= 0 && flag_idx < 3)
                    {
                        flagsCell->setValue(flagsColumnValues[flag_idx]);
                    }
                    else
                    {
                        flagsCell->setValue(LLStringUtil::null);
                    }
                }
                else
                {
                    flagsCell->setValue(LLStringUtil::null);
                }

                LLScrollListText* ageCell = static_cast<LLScrollListText*>(row->getColumn(ageColumnIndex));
                if (options.has("age_color"))
                {
                    ageCell->setColor(LLColor4(options["age_color"]));
                }
                else
                {
                    ageCell->setUseColor(false);
                }
            }
        }

        for (auto it = mRadarRowMap.begin(); it != mRadarRowMap.end(); )
        {
            if (seen_ids.find(it->first) == seen_ids.end())
            {
                mRadarList->deleteItem(it->second);
                it = mRadarRowMap.erase(it);
            }
            else
            {
                ++it;
            }
        }

        if (filter_dirty && mRadarList->isFiltered())
        {
            mRadarList->invalidateFilterCache();
        }

        mRadarList->setSuspendLayout(false);
        mRadarList->setNeedsSort(true);
        mRadarList->updateSort();
    }

    LLStringUtil::format_map_t name_count_args;
    name_count_args["[TOTAL]"] = stats["total"].asString();
    name_count_args["[IN_REGION]"] = stats["region"].asString();
    name_count_args["[IN_CHAT_RANGE]"] = stats["chatrange"].asString();
    LLScrollListColumn* column = mRadarList->getColumn("name");
    column->mHeader->setLabel(getString("avatar_name_count", name_count_args));
    column->mHeader->setToolTipArgs(name_count_args);

    mRadarList->refreshLineHeight();

    // Restore scroll position
    mRadarList->setScrollPos(lastScroll);

    updateButtons();
    mChangeSignal();
}

void FSPanelRadar::onColumnDisplayModeChanged()
{
    U32 column_config = gSavedSettings.getU32("FSRadarColumnConfig");
    std::vector<LLScrollListColumn::Params> column_params = mRadarList->getColumnInitParams();
    S32 column_padding = mRadarList->getColumnPadding();

    LLFloater* parent_floater{ nullptr };
    LLView* parent = getParent();
    while (parent)
    {
        parent_floater = dynamic_cast<LLFloater*>(parent);
        if (parent_floater)
        {
            break;
        }
        parent = parent->getParent();
    }
    if (!parent_floater)
    {
        return;
    }

    S32 default_width{ 0 };
    S32 new_width{ 0 };
    S32 min_width, min_height;
    parent_floater->getResizeLimits(&min_width, &min_height);

    std::string current_sort_col = mRadarList->getSortColumnName();
    bool current_sort_asc = mRadarList->getSortAscending();

    mRadarRowMap.clear();
    mRadarList->clearRows();
    mRadarList->clearColumns();
    mRadarList->updateLayout();

    for (const auto& p : column_params)
    {
        default_width += (p.width.pixel_width.getValue() + column_padding);

        LLScrollListColumn::Params params;
        params.header = p.header;
        params.name = p.name;
        params.halign = p.halign;
        params.sort_direction = p.sort_direction;
        params.sort_column = p.sort_column;
        params.tool_tip = p.tool_tip;

        if (column_config & mColumnBits[p.name.getValue()])
        {
            params.width = p.width;
            new_width += (params.width.pixel_width.getValue() + column_padding);
        }
        else
        {
            params.width.pixel_width.set(-1, true);
        }

        mRadarList->addColumn(params);
    }

    min_width -= (default_width - new_width - mLastResizeDelta);
    mLastResizeDelta = default_width - new_width;
    parent_floater->setResizeLimits(min_width, min_height);

    if (parent_floater->getRect().getWidth() < min_width)
    {
        parent_floater->reshape(min_width, parent_floater->getRect().getHeight());
    }

    if (current_sort_col.empty() ||
        (current_sort_col != "seen_sort" && mRadarList->getColumn(current_sort_col)->getWidth() == -1) ||
        (current_sort_col == "seen_sort" && mRadarList->getColumn("seen")->getWidth() == -1))
    {
        current_sort_col = "range";
        current_sort_asc = true;
    }
    mRadarList->sortByColumn(current_sort_col, current_sort_asc);
    mRadarList->setFilterColumn(0);

    mRadarList->dirtyColumns();
}

void FSPanelRadar::onColumnVisibilityChecked(const LLSD& userdata)
{
    std::string column = userdata.asString();
    U32 column_config = gSavedSettings.getU32("FSRadarColumnConfig");

    U32 new_value;
    if (U32 enabled = (mColumnBits[column] & column_config); enabled)
    {
        new_value = (column_config & ~mColumnBits[column]);
    }
    else
    {
        new_value = (column_config | mColumnBits[column]);
    }

    gSavedSettings.setU32("FSRadarColumnConfig", new_value);
}

bool FSPanelRadar::onEnableColumnVisibilityChecked(const LLSD& userdata)
{
    std::string column = userdata.asString();
    U32 column_config = gSavedSettings.getU32("FSRadarColumnConfig");

    return (mColumnBits[column] & column_config);
}
