/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#pragma once

/**
 * @file
 * @brief Bridges the IGraphics control hierarchy to platform accessibility APIs, via AccessKit (https://accesskit.dev)
 * Only compiled if IGRAPHICS_ACCESSKIT is defined
 */

#ifdef IGRAPHICS_ACCESSKIT

#include <atomic>
#include <mutex>
#include <string>
#include <vector>
#include <unordered_map>

#include "accesskit.h"

#include "IGraphicsStructs.h"

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

class IGraphics;
class IControl;

/** Maintains an AccessKit accessibility tree that mirrors the controls in an IGraphics context.
 * Platform classes inherit from this in order to own the AccessKit platform adapter.
 * The tree is rebuilt from IControl::GetAccessibleNodes() when controls are dirty, and only the nodes that changed are sent to the platform adapter.
 * Nothing is built unless assistive technology (e.g. a screen reader) is actually in use */
class IGraphicsAccessibility
{
public:
  IGraphicsAccessibility(IGraphics& graphics);
  virtual ~IGraphicsAccessibility();

  IGraphicsAccessibility(const IGraphicsAccessibility&) = delete;
  IGraphicsAccessibility& operator=(const IGraphicsAccessibility&) = delete;

  /** Perform any actions that were requested by assistive technology. Called once per frame on the UI thread, before controls are checked for dirtiness */
  void ProcessActions();

  /** Update the accessibility tree if necessary. Called once per frame on the UI thread
   * @param controlsDirty \c true if one or more controls were dirty this frame */
  void OnFrame(bool controlsDirty);

  /** AccessKit activation handler, called on the UI thread when assistive technology first asks for the tree. pUserData should be the IGraphicsAccessibility */
  static accesskit_tree_update* ActivationHandler(void* pUserData);

  /** AccessKit action handler, which may be called on any thread. pUserData should be the IGraphicsAccessibility */
  static void ActionHandler(accesskit_action_request* pRequest, void* pUserData);

protected:
  /** Call update_if_active on the platform adapter, and raise any resulting events */
  virtual void UpdateIfActive(accesskit_tree_update_factory factory, void* pUserData) = 0;

  /** @return The scale factor between IGraphics coordinates and the coordinates that the platform adapter expects, which by default is physical pixels */
  virtual double GetRootScale() const;

  /** Ask for the whole tree to be sent to the platform adapter on the next frame, even if no controls are dirty.
   * For platform adapters that call their activation handler on a thread other than the UI thread, where the tree can't be built in the handler. Can be called on any thread */
  void RequestFullUpdate();

  /** Call when assistive technology stops using the tree. Can be called on any thread */
  void SetInactive();

  IGraphics& mGraphics;

private:
  struct Node
  {
    accesskit_node_id id = 0;
    IAccessibleNode info;
    std::vector<accesskit_node_id> children;
    double scale = 0.; // Only used for the root node
    bool modal = false; // The first node of the modal control \see IGraphics::SetModalControl()
    bool textRun = false; // The contents of a node that describes editable text, which AccessKit wants as a child node \see IAccessibleNode::IsEditableText()
  };

  struct Action
  {
    accesskit_action action;
    accesskit_node_id target;
    bool hasValue = false;
    double value = 0.;
    bool hasText = false;
    std::string text;
    int selAnchor = 0;
    int selFocus = 0;
  };

  static constexpr accesskit_node_id kRootId = 1;
  static constexpr int kNodeIdxBits = 16;
  static constexpr accesskit_node_id kTextRunBit = 1 << (kNodeIdxBits - 1); // Set in the id of the text run of a node
  static constexpr int kMaxNodesPerControl = 1 << (kNodeIdxBits - 1);

  static accesskit_tree_update* UpdateFactory(void* pUserData);

  void BuildSnapshot(std::vector<Node>& nodes, accesskit_node_id& focus);
  accesskit_tree_update* MakeUpdate(bool full);
  accesskit_node* MakeNode(const Node& node) const;
  accesskit_node* MakeTextRunNode(const Node& node) const;
  uint32_t GetControlId(IControl* pControl);
  IControl* GetControlForNode(accesskit_node_id id, int& nodeIdx) const;
  /** @return \c true if the control is the IGraphics-drawn text entry, which is not in the main control stack, and it is being used */
  bool IsActiveTextEntry(IControl* pControl) const;

  std::vector<Node> mNodes; // The nodes that were last sent to the adapter
  std::unordered_map<IControl*, uint32_t> mControlIds;
  uint32_t mNextControlId = 1;
  std::atomic<bool> mActive { false };
  std::atomic<bool> mUpdateRequested { false };

  std::mutex mActionMutex;
  std::vector<Action> mActions;
};

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE

#endif // IGRAPHICS_ACCESSKIT
