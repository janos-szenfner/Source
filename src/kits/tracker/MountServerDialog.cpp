/*
 * Copyright 2026, RenkuOS project. All rights reserved.
 * SPDX-License-Identifier: MIT
 * Distributed under the terms of the MIT license.
 */

#include "MountServerDialog.h"

#include <Alert.h>
#include <Application.h>
#include <Button.h>
#include <Catalog.h>
#include <Directory.h>
#include <Entry.h>
#include <LayoutBuilder.h>
#include <Locale.h>
#include <Menu.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <Path.h>
#include <TextControl.h>

#include <netdb.h>
#include <unistd.h>

#include <fs_volume.h>

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "Commands.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "MountServerDialog"


static const uint32 kMsgMountServerNow = 'msmn';
static const uint32 kMsgProtocolChanged = 'prch';
static const uint32 kMsgUpdateMountPoint = 'msup';
static const uint32 kMsgMountPointEdited = 'mped';


namespace BPrivate {

enum {
	kProtocolSMB = 0,
	kProtocolNFS4,
	kProtocolNFS23
};

static const char* kProtocolNames[] = {
	"SMB/CIFS",
	"NFS4",
	"NFS2/3"
};


MountServerDialog::MountServerDialog()
	:
	BWindow(BRect(0, 0, 380, 0), B_TRANSLATE("Connect to server"),
		B_TITLED_WINDOW, B_NOT_ZOOMABLE | B_NOT_RESIZABLE
			| B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fMountPointAuto(true)
{
	BMenu* protocolMenu = new BMenu(B_TRANSLATE("SMB/CIFS"));
	protocolMenu->SetRadioMode(true);
	protocolMenu->SetLabelFromMarked(true);
	for (size_t i = 0; i < sizeof(kProtocolNames) / sizeof(kProtocolNames[0]);
			i++) {
		BMessage* message = new BMessage(kMsgProtocolChanged);
		message->AddInt32("protocol", (int32)i);
		protocolMenu->AddItem(new BMenuItem(kProtocolNames[i], message));
	}
	fProtocol = new BMenuField(B_TRANSLATE("Protocol:"), protocolMenu);
	protocolMenu->ItemAt(0)->SetMarked(true);

	fServer = new BTextControl(B_TRANSLATE("Server:"), NULL,
		new BMessage(kMsgUpdateMountPoint));
	fServer->SetModificationMessage(new BMessage(kMsgUpdateMountPoint));

	fShare = new BTextControl(B_TRANSLATE("Share:"), NULL,
		new BMessage(kMsgUpdateMountPoint));
	fShare->SetModificationMessage(new BMessage(kMsgUpdateMountPoint));

	fUser = new BTextControl(B_TRANSLATE("User:"), NULL, NULL);
	fPassword = new BTextControl(B_TRANSLATE("Password:"), NULL, NULL);
	fPassword->TextView()->HideTyping(true);

	fMountPoint = new BTextControl(B_TRANSLATE("Mount point:"), NULL, NULL);
	fMountPoint->SetModificationMessage(new BMessage(kMsgMountPointEdited));

	BButton* mountButton = new BButton(B_TRANSLATE("Mount"),
		new BMessage(kMsgMountServerNow));
	mountButton->MakeDefault(true);
	BButton* cancelButton = new BButton(B_TRANSLATE("Cancel"),
		new BMessage(B_QUIT_REQUESTED));

	BLayoutBuilder::Group<>(this, B_VERTICAL)
		.SetInsets(B_USE_WINDOW_INSETS)
		.AddGrid(B_USE_SMALL_SPACING, B_USE_SMALL_SPACING)
			.Add(fProtocol->CreateLabelLayoutItem(), 0, 0)
			.Add(fProtocol->CreateMenuBarLayoutItem(), 1, 0)
			.Add(fServer->CreateLabelLayoutItem(), 0, 1)
			.Add(fServer->CreateTextViewLayoutItem(), 1, 1)
			.Add(fShare->CreateLabelLayoutItem(), 0, 2)
			.Add(fShare->CreateTextViewLayoutItem(), 1, 2)
			.Add(fUser->CreateLabelLayoutItem(), 0, 3)
			.Add(fUser->CreateTextViewLayoutItem(), 1, 3)
			.Add(fPassword->CreateLabelLayoutItem(), 0, 4)
			.Add(fPassword->CreateTextViewLayoutItem(), 1, 4)
			.Add(fMountPoint->CreateLabelLayoutItem(), 0, 5)
			.Add(fMountPoint->CreateTextViewLayoutItem(), 1, 5)
		.End()
		.AddGroup(B_HORIZONTAL)
			.AddGlue()
			.Add(cancelButton)
			.Add(mountButton)
		.End()
	.End();

	fServer->MakeFocus(true);
	CenterOnScreen();
}


int32
MountServerDialog::_SelectedProtocol() const
{
	BMenuItem* item = fProtocol->Menu()->FindMarked();
	if (item == NULL)
		return kProtocolSMB;
	return fProtocol->Menu()->IndexOf(item);
}


void
MountServerDialog::_UpdateProtocol()
{
	bool smb = _SelectedProtocol() == kProtocolSMB;

	// user/password only mean something to SMB; NFS authenticates
	// with the caller's uid/gid (AUTH_SYS)
	fUser->SetEnabled(smb);
	fPassword->SetEnabled(smb);

	fShare->SetLabel(smb ? B_TRANSLATE("Share:")
		: B_TRANSLATE("Remote path:"));

	_UpdateMountPoint();
}


void
MountServerDialog::_UpdateMountPoint()
{
	// auto-fill tracks the share name only until the user types into
	// the mount point field themselves; once they do, their value wins
	if (!fMountPointAuto)
		return;

	BString share = fShare->Text();
	if (share.Length() == 0) {
		fMountPoint->SetText("");
		return;
	}

	// strip leading slashes/backslashes from the share name to
	// derive the default mount point; for nested remote paths only
	// the last component is used
	const char* name = share.String();
	while (*name == '/' || *name == '\\')
		name++;
	const char* last = strrchr(name, '/');
	if (last != NULL && last[1] != '\0')
		name = last + 1;

	BString path;
	path.SetToFormat("/boot/home/%s", name);
	fMountPoint->SetText(path.String());
}


void
MountServerDialog::_Mount()
{
	const char* server = fServer->Text();
	const char* share = fShare->Text();
	const char* mountPoint = fMountPoint->Text();

	if (server[0] == '\0' || share[0] == '\0' || mountPoint[0] == '\0') {
		BAlert* alert = new BAlert(B_TRANSLATE("Mount server"),
			B_TRANSLATE("Server, share and mount point must all be filled in."),
			B_TRANSLATE("OK"), NULL, NULL, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
		alert->Go();
		return;
	}

	// create the mount point directory if it does not exist
	struct stat statBuffer;
	if (stat(mountPoint, &statBuffer) != 0) {
		if (mkdir(mountPoint, 0755) != 0) {
			BString message;
			message.SetToFormat(B_TRANSLATE(
				"Could not create mount point '%s': %s"),
				mountPoint, strerror(errno));
			BAlert* alert = new BAlert(B_TRANSLATE("Mount server"),
				message.String(), B_TRANSLATE("OK"), NULL, NULL,
				B_WIDTH_AS_USUAL, B_WARNING_ALERT);
			alert->Go();
			return;
		}
	} else if (!S_ISDIR(statBuffer.st_mode)) {
		BString message;
		message.SetToFormat(B_TRANSLATE("'%s' exists and is not a directory."),
			mountPoint);
		BAlert* alert = new BAlert(B_TRANSLATE("Mount server"),
			message.String(), B_TRANSLATE("OK"), NULL, NULL, B_WIDTH_AS_USUAL,
			B_WARNING_ALERT);
		alert->Go();
		return;
	}

	BString parameters;
	const char* fsName;
	switch (_SelectedProtocol()) {
		case kProtocolNFS4:
		{
			if (share[0] != '/') {
				BAlert* alert = new BAlert(B_TRANSLATE("Mount server"),
					B_TRANSLATE("The remote path must start with '/'."),
					B_TRANSLATE("OK"), NULL, NULL, B_WIDTH_AS_USUAL,
					B_WARNING_ALERT);
				alert->Go();
				return;
			}
			parameters.SetToFormat("%s:%s", server, share);
			fsName = "nfs4";
			break;
		}

		case kProtocolNFS23:
		{
			if (share[0] != '/') {
				BAlert* alert = new BAlert(B_TRANSLATE("Mount server"),
					B_TRANSLATE("The remote path must start with '/'."),
					B_TRANSLATE("OK"), NULL, NULL, B_WIDTH_AS_USUAL,
					B_WARNING_ALERT);
				alert->Go();
				return;
			}

			// the legacy client only understands dotted-quad addresses
			struct hostent* host = gethostbyname(server);
			if (host == NULL || host->h_addrtype != AF_INET
				|| host->h_length != 4 || host->h_addr_list[0] == NULL) {
				BString message;
				message.SetToFormat(B_TRANSLATE(
					"Could not resolve server '%s' to an IPv4 address."),
					server);
				BAlert* alert = new BAlert(B_TRANSLATE("Mount server"),
					message.String(), B_TRANSLATE("OK"), NULL, NULL,
					B_WIDTH_AS_USUAL, B_WARNING_ALERT);
				alert->Go();
				return;
			}

			const unsigned char* address
				= (const unsigned char*)host->h_addr_list[0];
			char ip[16];
			snprintf(ip, sizeof(ip), "%u.%u.%u.%u",
				address[0], address[1], address[2], address[3]);

			char hostname[256];
			if (gethostname(hostname, sizeof(hostname)) != 0)
				strlcpy(hostname, "localhost", sizeof(hostname));
			hostname[sizeof(hostname) - 1] = '\0';

			parameters.SetToFormat("nfs:%s:%s,uid=%d,gid=%d,hostname=%s",
				ip, share, (int)getuid(), (int)getgid(), hostname);
			fsName = "nfs";
			break;
		}

		default:
			parameters.SetToFormat("server=%s,share=%s,user=%s,password=%s",
				server, share, fUser->Text(), fPassword->Text());
			fsName = "smbfs";
			break;
	}

	dev_t volume = fs_mount_volume(mountPoint, NULL, fsName, 0,
		parameters.String());
	if (volume < B_OK) {
		BString message;
		message.SetToFormat(B_TRANSLATE(
			"Could not mount the share: %s"),
			strerror(volume));
		BAlert* alert = new BAlert(B_TRANSLATE("Mount server"),
			message.String(), B_TRANSLATE("OK"), NULL, NULL, B_WIDTH_AS_USUAL,
			B_WARNING_ALERT);
		alert->Go();
		return;
	}

	// tell Tracker to open the new mount, as if the user had opened the
	// mount point folder themselves
	BMessage message(B_REFS_RECEIVED);
	BEntry entry(mountPoint);
	entry_ref ref;
	if (entry.GetRef(&ref) == B_OK)
		message.AddRef("refs", &ref);
	be_app->PostMessage(&message);

	PostMessage(B_QUIT_REQUESTED);
}


void
MountServerDialog::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgMountServerNow:
			_Mount();
			break;

		case kMsgUpdateMountPoint:
			_UpdateMountPoint();
			break;

		case kMsgProtocolChanged:
		{
			int32 protocol;
			if (message->FindInt32("protocol", &protocol) == B_OK) {
				BMenuItem* item = fProtocol->Menu()->ItemAt(protocol);
				if (item != NULL)
					item->SetMarked(true);
			}
			_UpdateProtocol();
			break;
		}

		case kMsgMountPointEdited:
			// modification messages are delivered asynchronously, so a
			// programmatic SetText() cannot be told apart from user input
			// with a flag - but only the user can have the field focused
			if (fMountPoint->TextView()->IsFocus())
				fMountPointAuto = false;
			break;

		default:
			BWindow::MessageReceived(message);
	}
}

} // namespace BPrivate
