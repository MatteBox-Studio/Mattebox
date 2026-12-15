#pragma once
class QAbstractItemView;

// Native accessible cells are indexed by presented row, not persistent identity.
// Rebind whenever a view adopts a different model.
namespace ItemViewAccessibility { void bind(QAbstractItemView *view); }
