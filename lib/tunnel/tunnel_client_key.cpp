/*
 * Client key registration, gated on physical presence. See tunnel_client_key.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "tunnel_client_key.h"

#include <errno.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/logging/CHIPLogging.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>

#include <dk_buttons_and_leds.h>
#include <platform/KeyValueStoreManager.h>

using namespace chip;

namespace tunnel {
namespace {

/* The key lives in Matter's own key-value store, which the SDK places under the
 * settings subtree it erases on every factory-reset path: ScheduleFactoryReset(),
 * the last-fabric-removed actions, and the full-NVS erase of
 * CONFIG_CHIP_FACTORY_RESET_ERASE_SETTINGS. Up to 1.2.0 it was stored at the
 * top-level settings key "tunnel/clientkey", which only the full-NVS erase
 * reaches, so on the example builds a registered key survived a factory reset.
 * All of those paths then reboot, which clears the copy in RAM, except the
 * last-fabric ERASE_ONLY and ERASE_AND_PAIRING_START actions; under those two
 * the old key stays in force until the next reboot.
 *
 * The replay ceiling deliberately stays outside that subtree (tunnel_replay.cpp):
 * clearing it would let commands signed before the reset be replayed if the same
 * client key were registered again. */
constexpr const char *kKvsKey = "tunnel/clientkey";
constexpr const char *kLegacySettingsKey = "tunnel/clientkey";

/* Button 4 on the nRF52840 DK. Buttons 1-3 are taken by the upstream
 * application (commissioning/factory reset, lock toggle, DFU), so this handler
 * is additive: registered via dk_button_handler_add() rather than by modifying
 * the application, which keeps this component drop-in. */
constexpr uint32_t kRegisterButtonMask = DK_BTN4_MSK;

void ButtonHandler(uint32_t button_state, uint32_t has_changed)
{
	if ((kRegisterButtonMask & has_changed) & button_state) {
		GetClientKeyStore().OpenWindow();
	}
}

struct button_handler gButtonHandler = {
	.cb = ButtonHandler,
};

ClientKeyStore gStore;

} // namespace

ClientKeyStore &GetClientKeyStore()
{
	return gStore;
}

CHIP_ERROR ClientKeyStore::Init()
{
	using chip::DeviceLayer::PersistedStorage::KeyValueStoreMgr;

	/* A key registered under 1.2.0 or earlier sits outside the erased
	 * subtree. It is deleted rather than migrated: it may be one that a
	 * factory reset should already have removed, and 2.0 clients must
	 * register again anyway for the new acknowledgement. */
	if (settings_subsys_init() == 0) {
		(void)settings_delete(kLegacySettingsKey);
	}

	uint8_t loaded[sizeof(mKey)];
	size_t loadedLen = 0;
	CHIP_ERROR err = KeyValueStoreMgr().Get(kKvsKey, loaded, sizeof(loaded), &loadedLen);
	if (err == CHIP_NO_ERROR && loadedLen != sizeof(mKey)) {
		err = CHIP_ERROR_INTEGRITY_CHECK_FAILED;
	}
	if (err == CHIP_NO_ERROR) {
		memcpy(mKey, loaded, sizeof(mKey));
		mKeyLen = sizeof(mKey);
	} else if (err != CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND) {
		/* Unreadable is treated as unregistered, which refuses every
		 * signed command until a key is registered again. */
		ChipLogError(Zcl, "tunnel-clientkey: stored key unreadable (%" CHIP_ERROR_FORMAT
				  "); treating as unregistered",
			     err.Format());
	}

	dk_button_handler_add(&gButtonHandler);

	ChipLogProgress(Zcl, "tunnel-clientkey: %s (press Button 4 to open a %u s "
			     "registration window)",
			mKeyLen ? "key registered" : "NO key registered",
			static_cast<unsigned>(kRegistrationWindowMs / 1000));
	return CHIP_NO_ERROR;
}

bool ClientKeyStore::WindowOpen() const
{
	return mWindowUntilMs != 0 && k_uptime_get() < mWindowUntilMs;
}

void ClientKeyStore::OpenWindow()
{
	mWindowUntilMs = k_uptime_get() + kRegistrationWindowMs;
	ChipLogProgress(Zcl, "tunnel-clientkey: registration window OPEN for %u s",
			static_cast<unsigned>(kRegistrationWindowMs / 1000));
}

CHIP_ERROR ClientKeyStore::Register(const ByteSpan &key)
{
	/* Physical presence is the whole security argument here; refusing
	 * outside the window is what stops a hub registering its own key. */
	VerifyOrReturnError(WindowOpen(), CHIP_ERROR_ACCESS_DENIED);
	VerifyOrReturnError(key.size() == sizeof(mKey), CHIP_ERROR_INVALID_ARGUMENT);

	/* Close the window immediately: one registration attempt per press.
	 * Leaving it open would let a racing hub overwrite the key just
	 * registered. It closes on failure too, so a retry needs a new press. */
	mWindowUntilMs = 0;

	/* Flash first, RAM after, as the replay ceiling does. If the write
	 * fails, the RAM key stays the one on flash; otherwise a reboot would
	 * quietly bring back the previous key. */
	const CHIP_ERROR err = chip::DeviceLayer::PersistedStorage::KeyValueStoreMgr().Put(
		kKvsKey, key.data(), sizeof(mKey));
	if (err != CHIP_NO_ERROR) {
		ChipLogError(Zcl, "tunnel-clientkey: persist failed (%" CHIP_ERROR_FORMAT
				  "); key not registered",
			     err.Format());
		return CHIP_ERROR_PERSISTED_STORAGE_FAILED;
	}

	memcpy(mKey, key.data(), sizeof(mKey));
	mKeyLen = sizeof(mKey);

	/* Drop any imported handle so the next verify re-imports the new key. */
	if (mImported != PSA_KEY_ID_NULL) {
		psa_destroy_key(mImported);
		mImported = PSA_KEY_ID_NULL;
	}

	ChipLogProgress(Zcl, "tunnel-clientkey: registered client key, window closed");
	return CHIP_NO_ERROR;
}

psa_status_t ClientKeyStore::Verify(const uint8_t *msg, size_t msg_len, const uint8_t *sig,
				    size_t sig_len)
{
	if (mKeyLen == 0) {
		return PSA_ERROR_BAD_STATE;
	}

	if (mImported == PSA_KEY_ID_NULL) {
		psa_status_t st = ImportPublicKey(Alg::Ed25519, mKey, mKeyLen, &mImported);
		if (st != PSA_SUCCESS) {
			ChipLogError(Zcl, "tunnel-clientkey: import failed: %d",
				     static_cast<int>(st));
			return st;
		}
	}

	return VerifyWith(mImported, Alg::Ed25519, msg, msg_len, sig, sig_len);
}

} // namespace tunnel
