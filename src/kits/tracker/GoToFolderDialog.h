/*
 * Copyright 2026, RenkuOS project. All rights reserved.
 * SPDX-License-Identifier: MIT
 * Distributed under the terms of the MIT license.
 */

#ifndef _GO_TO_FOLDER_DIALOG_H
#define _GO_TO_FOLDER_DIALOG_H


#include <Messenger.h>
#include <Window.h>


class BTextControl;


namespace BPrivate {

class GoToFolderDialog : public BWindow {
public:
								GoToFolderDialog(BMessenger target);

	virtual	void				MessageReceived(BMessage* message);

private:
			void				_Go();

			BMessenger			fTarget;
			BTextControl*		fPath;
};

} // namespace BPrivate

using namespace BPrivate;


#endif	// _GO_TO_FOLDER_DIALOG_H
