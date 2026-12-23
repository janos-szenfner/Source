/*
 * Copyright 2026, RenkuOS project. All rights reserved.
 * SPDX-License-Identifier: MIT
 * Distributed under the terms of the MIT license.
 */

#include "GoToFolderDialog.h"

#include <Alert.h>
#include <Button.h>
#include <Catalog.h>
#include <Directory.h>
#include <Entry.h>
#include <FindDirectory.h>
#include <LayoutBuilder.h>
#include <Locale.h>
#include <Path.h>
#include <String.h>
#include <TextControl.h>

#include "Commands.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "GoToFolderDialog"


static const uint32 kMsgGoToFolderNow = 'gtfn';


namespace BPrivate {

GoToFolderDialog::GoToFolderDialog(BMessenger target)
	:
	BWindow(BRect(0, 0, 380, 0), B_TRANSLATE("Go to folder"),
		B_TITLED_WINDOW, B_NOT_ZOOMABLE | B_NOT_RESIZABLE
			| B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fTarget(target)
{
	fPath = new BTextControl(B_TRANSLATE("Path:"), NULL, NULL);

	BButton* goButton = new BButton(B_TRANSLATE("Go"),
		new BMessage(kMsgGoToFolderNow));
	goButton->MakeDefault(true);
	BButton* cancelButton = new BButton(B_TRANSLATE("Cancel"),
		new BMessage(B_QUIT_REQUESTED));

	BLayoutBuilder::Group<>(this, B_VERTICAL)
		.SetInsets(B_USE_WINDOW_INSETS)
		.AddGrid(B_USE_SMALL_SPACING, B_USE_SMALL_SPACING)
			.Add(fPath->CreateLabelLayoutItem(), 0, 0)
			.Add(fPath->CreateTextViewLayoutItem(), 1, 0)
		.End()
		.AddGroup(B_HORIZONTAL)
			.AddGlue()
			.Add(cancelButton)
			.Add(goButton)
		.End()
	.End();

	fPath->MakeFocus(true);
	CenterOnScreen();
}


void
GoToFolderDialog::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgGoToFolderNow:
			_Go();
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}


void
GoToFolderDialog::_Go()
{
	BString path(fPath->Text());
	path.Trim();

	// tilde expansion, as in the shell and on other platforms
	if (path == "~" || path.StartsWith("~/")) {
		BPath home;
		if (find_directory(B_USER_DIRECTORY, &home) == B_OK) {
			if (path == "~")
				path = home.Path();
			else
				path.ReplaceFirst("~", home.Path());
		}
	}

	if (!path.StartsWith("/")) {
		BAlert* alert = new BAlert(B_TRANSLATE("Go to folder"),
			B_TRANSLATE("Please enter an absolute path, for example "
				"/boot/home/Documents."),
			B_TRANSLATE("OK"), NULL, NULL, B_WIDTH_AS_USUAL,
			B_WARNING_ALERT);
		alert->Go();
		return;
	}

	BEntry entry(path.String(), true);
	if (entry.InitCheck() != B_OK || !entry.Exists() || !entry.IsDirectory()) {
		BString text(B_TRANSLATE("The folder \"%path%\" could not be "
			"found."));
		text.ReplaceAll("%path%", path);
		BAlert* alert = new BAlert(B_TRANSLATE("Go to folder"),
			text.String(), B_TRANSLATE("OK"), NULL, NULL, B_WIDTH_AS_USUAL,
			B_WARNING_ALERT);
		alert->Go();
		return;
	}

	entry_ref ref;
	if (entry.GetRef(&ref) != B_OK)
		return;

	BMessage message(kSwitchDirectory);
	message.AddRef("refs", &ref);
	fTarget.SendMessage(&message);

	Quit();
}

} // namespace BPrivate
