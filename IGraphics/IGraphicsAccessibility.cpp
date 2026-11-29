/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

// N.B. this file is included by IGraphics.cpp, it should not be added to projects

#ifdef IGRAPHICS_ACCESSKIT

#include "IGraphicsAccessibility.h"
#include "IGraphics.h"
#include "IControl.h"
#include "ITextEntryControl.h"
#include "IPlugPluginBase.h"

#include <cstdlib>

using namespace iplug;
using namespace igraphics;

namespace
{
accesskit_role ToAccessKitRole(EAccessibleRole role)
{
  switch (role)
  {
    case EAccessibleRole::Group:        return ACCESSKIT_ROLE_GROUP;
    case EAccessibleRole::Label:        return ACCESSKIT_ROLE_LABEL;
    case EAccessibleRole::Button:       return ACCESSKIT_ROLE_BUTTON;
    case EAccessibleRole::Toggle:       return ACCESSKIT_ROLE_CHECK_BOX;
    case EAccessibleRole::Slider:       return ACCESSKIT_ROLE_SLIDER;
    case EAccessibleRole::ComboBox:     return ACCESSKIT_ROLE_COMBO_BOX;
    case EAccessibleRole::RadioGroup:   return ACCESSKIT_ROLE_RADIO_GROUP;
    case EAccessibleRole::RadioButton:  return ACCESSKIT_ROLE_RADIO_BUTTON;
    case EAccessibleRole::TabList:      return ACCESSKIT_ROLE_TAB_LIST;
    case EAccessibleRole::Tab:          return ACCESSKIT_ROLE_TAB;
    case EAccessibleRole::Meter:        return ACCESSKIT_ROLE_METER;
    case EAccessibleRole::Image:        return ACCESSKIT_ROLE_IMAGE;
    case EAccessibleRole::TextInput:    return ACCESSKIT_ROLE_TEXT_INPUT;
    default:                            return ACCESSKIT_ROLE_GENERIC_CONTAINER;
  }
}

// The length in bytes of each character (Unicode code point) in a UTF-8 string
void GetCharLengths(const char* str, std::vector<uint8_t>& lengths)
{
  lengths.clear();

  const size_t nBytes = strlen(str);

  for (size_t i = 0; i < nBytes;)
  {
    const unsigned char c = static_cast<unsigned char>(str[i]);
    size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    len = std::min(len, nBytes - i);
    lengths.push_back(static_cast<uint8_t>(len));
    i += len;
  }
}
} // namespace

IGraphicsAccessibility::IGraphicsAccessibility(IGraphics& graphics)
: mGraphics(graphics)
{
}

IGraphicsAccessibility::~IGraphicsAccessibility()
{
}

double IGraphicsAccessibility::GetRootScale() const
{
  return mGraphics.GetTotalScale();
}

uint32_t IGraphicsAccessibility::GetControlId(IControl* pControl)
{
  auto result = mControlIds.insert({pControl, mNextControlId});

  if (result.second)
    mNextControlId++;

  return result.first->second;
}

IControl* IGraphicsAccessibility::GetControlForNode(accesskit_node_id id, int& nodeIdx) const
{
  const uint32_t controlId = static_cast<uint32_t>(id >> kNodeIdxBits);
  nodeIdx = static_cast<int>(id & (kTextRunBit - 1)); // A text run stands for the node that it belongs to

  for (auto& entry : mControlIds)
  {
    // The control may have been removed since the tree was last updated
    if (entry.second == controlId && (mGraphics.GetControlIdx(entry.first) >= 0 || IsActiveTextEntry(entry.first)))
      return entry.first;
  }

  return nullptr;
}

bool IGraphicsAccessibility::IsActiveTextEntry(IControl* pControl) const
{
  ITextEntryControl* pTextEntry = mGraphics.GetTextEntryControl();

  return pTextEntry && pControl == pTextEntry && pTextEntry->EditInProgress();
}

void IGraphicsAccessibility::BuildSnapshot(std::vector<Node>& nodes, accesskit_node_id& focus)
{
  const int nControls = mGraphics.NControls();

  nodes.clear();
  nodes.reserve(nControls + 1);
  focus = kRootId;

  int focusNodeIdx = 0;
  IControl* pFocus = mGraphics.GetKeyboardFocus(&focusNodeIdx);
  IControl* pModal = mGraphics.GetModalControl();

  nodes.emplace_back();
  nodes[0].id = kRootId;
  nodes[0].info.bounds = mGraphics.GetBounds();
  nodes[0].scale = GetRootScale();

  if (auto* pPlug = dynamic_cast<IPluginBase*>(mGraphics.GetDelegate()))
    nodes[0].info.label.Set(pPlug->GetPluginName());

  std::unordered_map<IControl*, size_t> controlNodes; // Indices of the first node of each control that is exposed
  std::unordered_map<IControl*, uint32_t> controlIds;
  IAccessibleNodeList controlNodeList;

  auto addControl = [&](IControl* pControl) {
    controlNodeList.clear();
    pControl->GetAccessibleNodes(controlNodeList);

    if (controlNodeList.empty() || controlNodeList[0].role == EAccessibleRole::None)
      return false;

    const uint32_t controlId = GetControlId(pControl);
    controlIds[pControl] = controlId;

    // The parent is the closest container that is itself exposed
    size_t parentNode = 0;

    for (IControl* pParent = pControl->GetParent(); pParent; pParent = pParent->GetParent())
    {
      auto itr = controlNodes.find(pParent);

      if (itr != controlNodes.end())
      {
        parentNode = itr->second;
        break;
      }
    }

    const size_t firstNode = nodes.size();
    const accesskit_node_id firstId = static_cast<accesskit_node_id>(controlId) << kNodeIdxBits;
    const int nNodes = std::min(static_cast<int>(controlNodeList.size()), kMaxNodesPerControl);

    controlNodes[pControl] = firstNode;
    nodes[parentNode].children.push_back(firstId);

    for (int n = 0; n < nNodes; n++)
    {
      const accesskit_node_id id = firstId | static_cast<accesskit_node_id>(n);
      const IAccessibleNode& info = controlNodeList[n];

      nodes.emplace_back();
      nodes.back().id = id;
      nodes.back().info = info;
      nodes.back().modal = n == 0 && pControl == pModal;

      if (n > 0)
        nodes[firstNode].children.push_back(id);

      if (pControl == pFocus && n == focusNodeIdx)
        focus = id;

      if (info.IsEditableText())
      {
        // AccessKit reads the contents of a text field from a child node
        nodes.back().children.push_back(id | kTextRunBit);
        nodes.emplace_back();
        Node& run = nodes.back();
        run.id = id | kTextRunBit;
        run.textRun = true;
        run.info.valueText.Set(info.valueText.Get());
        run.info.bounds = info.textBounds.Empty() ? info.bounds : info.textBounds;
        run.info.textCharWidths = info.textCharWidths;
      }
    }

    return true;
  };

  for (int i = 0; i < nControls; i++)
  {
    IControl* pControl = mGraphics.GetControl(i);

    // While a control is modal, only it and its children are exposed
    if (!pControl->IsHidden() && mGraphics.ControlIsInModalScope(pControl))
      addControl(pControl);
  }

  // The IGraphics-drawn text entry is not in the main control stack. It has the focus for as long as it is being used
  ITextEntryControl* pTextEntry = mGraphics.GetTextEntryControl();

  if (IsActiveTextEntry(pTextEntry) && addControl(pTextEntry))
    focus = nodes[controlNodes[pTextEntry]].id;

  // Forget controls that are no longer exposed, so that the map doesn't grow
  mControlIds.swap(controlIds);
}

accesskit_node* IGraphicsAccessibility::MakeNode(const Node& node) const
{
  const IAccessibleNode& info = node.info;
  const bool isRoot = node.id == kRootId;

  if (node.textRun)
    return MakeTextRunNode(node);

  const bool isEditableText = info.IsEditableText();

  accesskit_node* pNode = accesskit_node_new(isRoot ? ACCESSKIT_ROLE_WINDOW : ToAccessKitRole(info.role));

  accesskit_node_set_bounds(pNode, accesskit_rect { info.bounds.L, info.bounds.T, info.bounds.R, info.bounds.B });

  if (isRoot)
    accesskit_node_set_transform(pNode, accesskit_affine_scale(node.scale));

  if (!node.children.empty())
    accesskit_node_set_children(pNode, node.children.size(), node.children.data());

  if (info.role == EAccessibleRole::Label)
  {
    // The text of a label is its value
    accesskit_node_set_value(pNode, info.label.Get());
  }
  else
  {
    if (info.label.GetLength())
      accesskit_node_set_label(pNode, info.label.Get());

    // The value of editable text is in its text run
    if (info.valueText.GetLength() && !isEditableText)
      accesskit_node_set_value(pNode, info.valueText.Get());
  }

  if (isEditableText)
  {
    std::vector<uint8_t> charLengths;
    GetCharLengths(info.valueText.Get(), charLengths);

    const int nChars = static_cast<int>(charLengths.size());
    const accesskit_node_id runId = node.id | kTextRunBit;

    accesskit_text_selection selection;
    selection.anchor = { runId, static_cast<size_t>(Clip(info.textSelAnchor, 0, nChars)) };
    selection.focus = { runId, static_cast<size_t>(Clip(info.textSelFocus, 0, nChars)) };
    accesskit_node_set_text_selection(pNode, selection);
  }

  if (info.description.GetLength())
    accesskit_node_set_description(pNode, info.description.Get());

  if (info.hasNumericValue)
  {
    accesskit_node_set_numeric_value(pNode, info.value);
    accesskit_node_set_min_numeric_value(pNode, info.min);
    accesskit_node_set_max_numeric_value(pNode, info.max);
    accesskit_node_set_numeric_value_step(pNode, info.step);
  }

  if (info.toggled >= 0)
    accesskit_node_set_toggled(pNode, info.toggled ? ACCESSKIT_TOGGLED_TRUE : ACCESSKIT_TOGGLED_FALSE);

  if (info.expanded >= 0)
    accesskit_node_set_expanded(pNode, info.expanded > 0);

  if (node.modal)
    accesskit_node_set_modal(pNode);

  if (info.role == EAccessibleRole::RadioButton)
    accesskit_node_set_toggled(pNode, info.selected ? ACCESSKIT_TOGGLED_TRUE : ACCESSKIT_TOGGLED_FALSE);
  else if (info.role == EAccessibleRole::Tab)
    accesskit_node_set_selected(pNode, info.selected);

  if (info.disabled)
  {
    accesskit_node_set_disabled(pNode);
  }
  else
  {
    if (info.focusable)
      accesskit_node_add_action(pNode, ACCESSKIT_ACTION_FOCUS);

    switch (info.role)
    {
      case EAccessibleRole::Button:
      case EAccessibleRole::Toggle:
      case EAccessibleRole::ComboBox:
      case EAccessibleRole::RadioButton:
      case EAccessibleRole::Tab:
        accesskit_node_add_action(pNode, ACCESSKIT_ACTION_CLICK);
        break;
      case EAccessibleRole::Slider:
        accesskit_node_add_action(pNode, ACCESSKIT_ACTION_INCREMENT);
        accesskit_node_add_action(pNode, ACCESSKIT_ACTION_DECREMENT);
        accesskit_node_add_action(pNode, ACCESSKIT_ACTION_SET_VALUE);
        break;
      case EAccessibleRole::TextInput:
        if (isEditableText)
        {
          accesskit_node_add_action(pNode, ACCESSKIT_ACTION_SET_VALUE);
          accesskit_node_add_action(pNode, ACCESSKIT_ACTION_REPLACE_SELECTED_TEXT);
          accesskit_node_add_action(pNode, ACCESSKIT_ACTION_SET_TEXT_SELECTION);
        }
        break;
      default:
        break;
    }
  }

  return pNode;
}

accesskit_node* IGraphicsAccessibility::MakeTextRunNode(const Node& node) const
{
  const IAccessibleNode& info = node.info;
  const char* str = info.valueText.Get();

  accesskit_node* pNode = accesskit_node_new(ACCESSKIT_ROLE_TEXT_RUN);

  accesskit_node_set_bounds(pNode, accesskit_rect { info.bounds.L, info.bounds.T, info.bounds.R, info.bounds.B });
  accesskit_node_set_value(pNode, str);
  accesskit_node_set_text_direction(pNode, ACCESSKIT_TEXT_DIRECTION_LEFT_TO_RIGHT);

  std::vector<uint8_t> charLengths;
  GetCharLengths(str, charLengths);
  accesskit_node_set_character_lengths(pNode, charLengths.size(), charLengths.data());

  // A word starts where whitespace is followed by something else, which is where ITextEntryControl stops when moving by word.
  // The first character is implicitly the start of a word. Indices are 8-bit, so words can't be reported in the rest of a very long text
  std::vector<uint8_t> wordStarts;
  bool prevIsSpace = false;

  for (size_t i = 0, byte = 0; i < charLengths.size() && i < 256; byte += charLengths[i++])
  {
    const bool isSpace = str[byte] == ' ' || str[byte] == '\t';

    if (prevIsSpace && !isSpace)
      wordStarts.push_back(static_cast<uint8_t>(i));

    prevIsSpace = isSpace;
  }

  accesskit_node_set_word_starts(pNode, wordStarts.size(), wordStarts.data());

  if (info.textCharWidths.size() == charLengths.size())
  {
    std::vector<float> positions(charLengths.size());
    float position = 0.f;

    for (size_t i = 0; i < positions.size(); i++)
    {
      positions[i] = position;
      position += info.textCharWidths[i];
    }

    accesskit_node_set_character_positions(pNode, positions.size(), positions.data());
    accesskit_node_set_character_widths(pNode, info.textCharWidths.size(), info.textCharWidths.data());
  }

  return pNode;
}

accesskit_tree_update* IGraphicsAccessibility::MakeUpdate(bool full)
{
  std::vector<Node> nodes;
  accesskit_node_id focus = kRootId;
  BuildSnapshot(nodes, focus);

  accesskit_tree_update* pUpdate = accesskit_tree_update_with_capacity_and_focus(full ? nodes.size() : 0, focus);

  if (full)
  {
    accesskit_tree_info* pTreeInfo = accesskit_tree_info_new(kRootId);
    accesskit_tree_info_set_toolkit_name(pTreeInfo, "iPlug2 IGraphics");
    accesskit_tree_update_set_tree_info(pUpdate, pTreeInfo);

    for (auto& node : nodes)
      accesskit_tree_update_push_node(pUpdate, node.id, MakeNode(node));
  }
  else
  {
    std::unordered_map<accesskit_node_id, const Node*> prevNodes;
    prevNodes.reserve(mNodes.size());

    for (auto& node : mNodes)
      prevNodes[node.id] = &node;

    for (auto& node : nodes)
    {
      auto itr = prevNodes.find(node.id);

      // Nodes that were removed don't need to be listed, since they are no longer amongst the children of any node
      if (itr == prevNodes.end() || itr->second->info != node.info || itr->second->children != node.children || itr->second->scale != node.scale || itr->second->modal != node.modal || itr->second->textRun != node.textRun)
        accesskit_tree_update_push_node(pUpdate, node.id, MakeNode(node));
    }
  }

  mNodes.swap(nodes);

  return pUpdate;
}

accesskit_tree_update* IGraphicsAccessibility::ActivationHandler(void* pUserData)
{
  auto* pThis = static_cast<IGraphicsAccessibility*>(pUserData);
  pThis->mActive = true;
  return pThis->MakeUpdate(true);
}

accesskit_tree_update* IGraphicsAccessibility::UpdateFactory(void* pUserData)
{
  auto* pThis = static_cast<IGraphicsAccessibility*>(pUserData);
  const bool full = !pThis->mActive.exchange(true);
  return pThis->MakeUpdate(full);
}

void IGraphicsAccessibility::ActionHandler(accesskit_action_request* pRequest, void* pUserData)
{
  auto* pThis = static_cast<IGraphicsAccessibility*>(pUserData);

  Action action;
  action.action = pRequest->action;
  action.target = pRequest->target_node;

  if (pRequest->data.has_value)
  {
    if (pRequest->data.value.tag == ACCESSKIT_ACTION_DATA_NUMERIC_VALUE)
    {
      action.hasValue = true;
      action.value = pRequest->data.value.numeric_value;
    }
    else if (pRequest->data.value.tag == ACCESSKIT_ACTION_DATA_VALUE && pRequest->data.value.value)
    {
      action.hasValue = true;
      action.value = std::atof(pRequest->data.value.value);
      action.hasText = true;
      action.text = pRequest->data.value.value;
    }
    else if (pRequest->data.value.tag == ACCESSKIT_ACTION_DATA_SET_TEXT_SELECTION)
    {
      // A node only has one text run, so the positions are positions in the text of the node
      action.selAnchor = static_cast<int>(pRequest->data.value.set_text_selection.anchor.character_index);
      action.selFocus = static_cast<int>(pRequest->data.value.set_text_selection.focus.character_index);
    }
  }

  accesskit_action_request_free(pRequest);

  // This can be called on a thread other than the UI thread, so the action is performed on the next frame
  std::lock_guard<std::mutex> lock(pThis->mActionMutex);
  pThis->mActions.push_back(action);
}

void IGraphicsAccessibility::ProcessActions()
{
  std::vector<Action> actions;

  {
    std::lock_guard<std::mutex> lock(mActionMutex);
    actions.swap(mActions);
  }

  for (auto& action : actions)
  {
    int nodeIdx = 0;
    IControl* pControl = GetControlForNode(action.target, nodeIdx);

    if (!pControl)
      continue;

    const bool isTextEntry = IsActiveTextEntry(pControl);

    if (!isTextEntry && (pControl->IsHidden() || pControl->IsDisabled() || !mGraphics.ControlIsInModalScope(pControl)))
      continue;

    switch (action.action)
    {
      case ACCESSKIT_ACTION_FOCUS:
        // The text entry already has the focus, and can't be given the keyboard focus because it is not in the main control stack
        if (!isTextEntry)
          mGraphics.SetKeyboardFocus(pControl, nodeIdx);
        break;
      case ACCESSKIT_ACTION_CLICK:
        pControl->OnAccessibleAction(EAccessibleAction::Click, nodeIdx);
        break;
      case ACCESSKIT_ACTION_INCREMENT:
        pControl->OnAccessibleAction(EAccessibleAction::Increment, nodeIdx);
        break;
      case ACCESSKIT_ACTION_DECREMENT:
        pControl->OnAccessibleAction(EAccessibleAction::Decrement, nodeIdx);
        break;
      case ACCESSKIT_ACTION_SET_VALUE:
        if (action.hasText && pControl->OnAccessibleTextAction(EAccessibleAction::SetValue, nodeIdx, action.text.c_str(), -1, -1))
          break;
        if (action.hasValue)
          pControl->OnAccessibleAction(EAccessibleAction::SetValue, nodeIdx, action.value);
        break;
      case ACCESSKIT_ACTION_REPLACE_SELECTED_TEXT:
        if (action.hasText)
          pControl->OnAccessibleTextAction(EAccessibleAction::ReplaceSelectedText, nodeIdx, action.text.c_str(), -1, -1);
        break;
      case ACCESSKIT_ACTION_SET_TEXT_SELECTION:
        pControl->OnAccessibleTextAction(EAccessibleAction::SetTextSelection, nodeIdx, nullptr, action.selAnchor, action.selFocus);
        break;
      default:
        break;
    }
  }
}

void IGraphicsAccessibility::RequestFullUpdate()
{
  mActive = false;
  mUpdateRequested = true;
}

void IGraphicsAccessibility::SetInactive()
{
  mActive = false;
}

void IGraphicsAccessibility::OnFrame(bool controlsDirty)
{
  const bool updateRequested = mUpdateRequested.exchange(false);

  if (controlsDirty || updateRequested)
    UpdateIfActive(UpdateFactory, this);
}

#endif // IGRAPHICS_ACCESSKIT
