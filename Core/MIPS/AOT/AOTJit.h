// Copyright (c) 2026 PPSSPP Project contributors.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.
//
// This file is part of PPSSPP and is licensed under GPL-2.0-or-later.

#pragma once

class MIPSState;

namespace MIPSComp {

bool AOTJitSupported();

class JitInterface;
JitInterface *CreateAOTJit(MIPSState *mipsState);

}  // namespace MIPSComp
