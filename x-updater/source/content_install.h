#pragma once

#include "catalog.h"

bool content_install(Update *update, Channel channel, const Asset *asset,
                    const char *archive, OperationProgress progress);
