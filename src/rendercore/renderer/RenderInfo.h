#pragma once
// RenderInfo.h — XGraphics → XAA/XSR unified render data channel (placeholder).
//
// Architecture (confirmed 2026-09-27, see docs/design/XAA_XSR_AND_XGRAPHICS_NEXT_PHASE.md):
//
//                XAA / XSR
//                    ↑
//            Unified Render Data (RenderInfo)
//                    ↑
//        ┌───────────┴───────────┐
//        │                       │
//  XGraphics native          Other backend
//  data provider layer       data layers (Adapter)
//
// XAA/XSR receives render data only through this unified interface. XGraphics
// backends are the native data providers (most complete capabilities). Other
// rendering backends may plug in a data provider layer (official Adapter SDK,
// future — API intentionally undecided).
//
// TODO(XAA/XSR): This file is an architecture placeholder ONLY. It exists so
// the interface position is fixed now and future XAA/XSR development continues
// directly from here. It must NOT:
//   - collect any render data yet,
//   - hook into XAA/XSR algorithms,
//   - change current rendering behavior.
// The real RenderInfo field set (Color / Depth / Motion / Normal / ...) and the
// final provider contract are intentionally NOT decided yet — do not pre-lock.

// ---- Unified render data (placeholder) ----
// Future per-frame render info passed from a backend data provider layer to
// XAA/XSR. Deliberately empty: fields will be defined when XAA/XSR development
// starts (e.g. Color / Depth / Motion / Normal — final set undecided).
struct RenderInfo {
    // TODO(XAA/XSR): define the unified render info fields here.
    // Color / Depth / Motion / Normal / ... — final field set NOT decided yet.
};

// ---- Unified data receiving layer (placeholder interface) ----
// XAA/XSR consumes render data through this interface. The native provider is
// the XGraphics backend itself; other backends provide data through an adapter
// layer built on the future official Adapter SDK (API not decided yet).
//
// TODO(XAA/XSR): implement the provider contract when XAA/XSR development
// starts. Until then this interface is unused and acquires nothing.
class IRenderInfoProvider {
public:
    virtual ~IRenderInfoProvider() = default;

    // Returns the unified render data for the current frame.
    // TODO(XAA/XSR): placeholder — always returns nullptr until XAA/XSR is
    // implemented. Signature intentionally provisional (not final API).
    virtual const RenderInfo* AcquireRenderInfo() { return nullptr; }
};
