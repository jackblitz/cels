/** @file window_content.h
 * @brief Cross-TU external-linkage composable prototype for WindowContent.
 */
#ifndef CELS_EXAMPLE_WINDOW_CONTENT_H
#define CELS_EXAMPLE_WINDOW_CONTENT_H

#include "window.h"

/** Container composable subscribing to hoisted `const WindowState *win`. */
CelComposableDecl(WindowContent, const WindowState *, win);

#endif /* CELS_EXAMPLE_WINDOW_CONTENT_H */
