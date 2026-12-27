#include "LicensingBoundary.h"

#include <algorithm>

namespace chordengine::licensing
{
namespace
{
// JSON field readers for the auth file (a value written by this class).
bool flagAt(const platform::Json& object, const char* name, bool fallback)
{
    if (!object.isObject() || !object.has(name) || object[name].isNull())
        return fallback;
    const auto& value = object[name];
    if (value.isBool())
        return value.asBool();
    return varNumber(value) != 0.0;
}

int intAt(const platform::Json& object, const char* name, int fallback)
{
    if (!object.isObject() || !object.has(name) || object[name].isNull())
        return fallback;
    return static_cast<int>(varNumber(object[name]));
}

bool isNumber(const platform::Json& value)
{
    return value.isNumber();
}

std::optional<platform::Json> readObject(const std::filesystem::path& file)
{
    const auto stored = platform::readFile(file, 1u << 20);
    if (!stored.has_value())
        return std::nullopt;
    auto document = platform::Json::parse(*stored);
    if (!document.has_value() || !document->isObject())
        return std::nullopt;
    return document;
}

// The same, not while another process is replacing the file.
std::optional<platform::Json> readShared(const std::filesystem::path& file)
{
    if (file.empty())
        return std::nullopt;
    const platform::FileLock lock(file);
    return readObject(file);
}

// Everything in the file that belongs to the account, as one comparable text.
std::string accountPart(const platform::Json& stored)
{
    std::string text;
    for (const char* field : { "token", "display_name", "subscribed", "plugin_entitled", "subscription_entitles",
                               "license_entitles", "license_account_active", "license_device_active",
                               "license_status", "devices_used", "device_limit", "verified_at" })
        text += stored[field].dump() + '\n';
    return text;
}

CachedEntitlement storedEntitlement(const platform::Json& parsed)
{
    CachedEntitlement cached;
    cached.entitled = flagAt(parsed, "plugin_entitled", false);
    cached.subscribed = flagAt(parsed, "subscribed", false);
    cached.subscriptionEntitles = flagAt(parsed, "subscription_entitles", false);
    cached.licenseEntitles = flagAt(parsed, "license_entitles", false);
    cached.licenseAccountActive = flagAt(parsed, "license_account_active", false);
    cached.licenseDeviceActive = flagAt(parsed, "license_device_active", false);
    cached.licenseStatus = varText(parsed["license_status"]);
    if (cached.licenseStatus.empty())
        cached.licenseStatus = licenseStatusNone;
    cached.devicesUsed = intAt(parsed, "devices_used", 0);
    cached.deviceLimit = intAt(parsed, "device_limit", deviceActivationLimit);

    // A cache that claims access but names no route is not trusted, and
    // `licensed` is re-derived by applyCachedEntitlement from the route's own
    // window - never from the stored flag alone.
    if (offlineGraceDays(cached) <= 0.0)
    {
        cached.entitled = false;
        cached.licenseEntitles = false;
        cached.subscriptionEntitles = false;
    }
    return cached;
}
} // namespace

LicensingBoundary::LicensingBoundary(AuthService& auth, UpdateService& update,
                                     std::filesystem::path authFile)
    : auth_(auth), update_(update), authFile_(std::move(authFile))
{
    model_.requestLinkStart = [this]
    {
        const auto weakThis = lifetime_.weak();
        auto* const owner = this;
        // The product is EXPLICIT: the endpoint must never have to infer it
        // from the display device name, and the device id travels with the
        // pairing so the token carries this installation's identity.
        auth_.start(std::string(deviceName), std::string(productVersion),
                    std::string(productSlug), deviceId_,
                    [weakThis, owner](HttpReply reply)
                    {
                        if (platform::LifetimeToken::alive(weakThis))
                            owner->deliverAuthStartReply(reply);
                    });
    };

    model_.requestLinkPoll = [this](const std::string& deviceCode)
    {
        const auto weakThis = lifetime_.weak();
        auto* const owner = this;
        auth_.poll(deviceCode,
                   [weakThis, owner](HttpReply reply)
                   {
                       if (platform::LifetimeToken::alive(weakThis))
                           owner->deliverAuthPollReply(reply);
                   });
    };

    model_.requestEntitlements = [this](const std::string& token)
    {
        const auto weakThis = lifetime_.weak();
        auto* const owner = this;
        auth_.entitlements(token,
                           [weakThis, owner, token](HttpReply reply)
                           {
                               // An answer about an account that was signed
                               // out (or replaced) meanwhile is dropped.
                               if (platform::LifetimeToken::alive(weakThis) && owner->model_.token() == token)
                                   owner->deliverEntitlementsReply(reply);
                           });
    };

    model_.requestLogout = [this](const std::string& token)
    {
        const auto weakThis = lifetime_.weak();
        auto* const owner = this;
        (void) owner;
        (void) weakThis;
        auth_.logout(token, [](HttpReply) {});
    };

    model_.requestLicenseActivation = [this](const std::string& licenseKey)
    {
        const auto weakThis = lifetime_.weak();
        auto* const owner = this;
        // The device id is required by the endpoint; the label and platform
        // are display-only and bounded server-side. The key is never stored.
        auth_.activateLicense(model_.token(), licenseKey, deviceId_, deviceLabel(),
                              platform::operatingSystemName(),
                              std::string(productVersion),
                              [weakThis, owner](HttpReply reply)
                              {
                                  if (platform::LifetimeToken::alive(weakThis))
                                      owner->deliverActivateLicenseReply(reply);
                              });
    };

    model_.requestUpdateCheck = [this]
    {
        // The shipped service performs no I/O (there is no plugin-facing
        // update API), so this stays a message-thread operation.
        const auto result = update_.check();
        model_.onUpdateResult(result.available, result.latestVersion, result.status);
    };
}

LicensingBoundary::~LicensingBoundary()
{
    model_.requestLinkStart = nullptr;
    model_.requestLinkPoll = nullptr;
    model_.requestEntitlements = nullptr;
    model_.requestLogout = nullptr;
    model_.requestLicenseActivation = nullptr;
    model_.requestUpdateCheck = nullptr;
    gateSink_ = nullptr;
}

std::int64_t LicensingBoundary::settledTime(std::int64_t fileTime) const noexcept
{
    // File times are coarse (a millisecond, two seconds on some disks): a
    // second write can carry the same time, so a fresh file is read again.
    return nowMs() - fileTime > 2000 ? fileTime : 0;
}

std::int64_t LicensingBoundary::nowMs() const noexcept
{
    return platform::currentTimeMillis();
}

// The owner-visible name of this computer, beside the deactivate button.
std::string LicensingBoundary::deviceLabel() const
{
    const auto name = text::trim(platform::computerName());
    return name.empty() ? std::string(deviceName) : name;
}

void LicensingBoundary::initialise()
{
    loadAuthFile();
    model_.applyCachedEntitlement(nowMs());
    publishGate();
}

void LicensingBoundary::setGateSink(std::function<void(bool)> sink)
{
    gateSink_ = std::move(sink);
    publishedGate_ = -1;
    publishGate();
}

void LicensingBoundary::publishGate()
{
    // Published on change only, so the sink is not rewritten ten times a
    // second and a gate set by someone else stays until the decision moves.
    const int open = expiredGateActive() ? 0 : 1;
    if (gateSink_ && open != publishedGate_)
    {
        publishedGate_ = open;
        gateSink_(open == 1);
    }
}

void LicensingBoundary::setInfoPageVisible(bool visible) noexcept
{
    (void) visible;
}

void LicensingBoundary::notePlaybackStarted()
{
    model_.notePlaybackStarted();
}

void LicensingBoundary::tick(double deltaMs)
{
    // One step of the reference's onTimer: the usage clock first, then the
    // auth driver (prime / poll / re-verify).
    const bool trialWasRunning = model_.trialRunning();
    const bool expiredNow = model_.advanceTrial(deltaMs);
    model_.tick();

    publishGate();

    const bool answer = model_.consumePersistenceDirty();
    bool save = answer || expiredNow;
    if (trialWasRunning && ++trialSaveCounter_ >= trialSaveTicks)
        save = true;
    if (save)
    {
        trialSaveCounter_ = 0;
        saveAuthFile(answer ? Save::answer : Save::trial);
    }

    if (pendingUrl_.empty() && !model_.snapshot().verificationUrl.empty())
        pendingUrl_ = model_.snapshot().verificationUrl;
}

void LicensingBoundary::refreshNow()
{
    model_.requestVerificationNow();
}

void LicensingBoundary::flushTrial()
{
    if (model_.snapshot().trialStarted || model_.snapshot().trialExpired)
        saveAuthFile(Save::trial);
}

bool LicensingBoundary::reloadIfChangedOnDisk(std::int64_t now)
{
    // Read before the content, so a write in between is seen next time.
    const auto fileTime = authFile_.empty() ? 0 : platform::fileModificationTimeMs(authFile_);
    if (fileTime == 0 || fileTime == authFileTimeMs_)
        return false;
    const auto& snapshot = model_.snapshot();
    if (snapshot.polling || snapshot.activationPending || snapshot.phase == Phase::linking)
        return false;
    // Unreadable for a moment: try again later, never sign out because of it.
    const auto stored = readShared(authFile_);
    if (!stored.has_value())
        return false;
    authFileTimeMs_ = settledTime(fileTime);

    // Keep this session's trial progress: the smaller remaining budget wins.
    const auto remaining = snapshot.trialMs;
    const auto expired = snapshot.trialExpired;
    readTrial(*stored);
    if (expired || remaining < model_.snapshot().trialMs)
        model_.restoreTrial(remaining, expired);

    const auto account = accountPart(*stored);
    const bool accountChanged = account != knownAccount_;
    if (accountChanged)
    {
        const auto token = varText((*stored)["token"]);
        const auto user = varText((*stored)["display_name"]);
        const auto verifiedAt = static_cast<std::int64_t>(varNumber((*stored)["verified_at"]));
        // Another account (or none) is verified by this instance itself; the
        // same one was just verified by the instance that wrote it.
        if (token == model_.token())
            model_.adoptVerifiedAnswer(user, storedEntitlement(*stored), verifiedAt);
        else
            model_.loadToken(token, user, storedEntitlement(*stored), verifiedAt);
        if (const auto id = varText((*stored)["device_id"]); isDeviceIdFormat(id))
            deviceId_ = normalizeDeviceId(id);
        // Never earlier than the answer just read (another process wrote it).
        model_.applyCachedEntitlement(std::max(now, nowMs()));
        knownAccount_ = account;
        knownToken_ = token;
    }
    publishGate();
    return accountChanged;
}

void LicensingBoundary::signInButtonClicked()
{
    model_.signInOrCancel();
    pendingUrl_ = model_.snapshot().verificationUrl;
    publishGate();
    if (model_.consumePersistenceDirty())
        saveAuthFile(Save::account);
}

void LicensingBoundary::signOutButtonClicked()
{
    model_.signOut();
    publishGate();
    (void) model_.consumePersistenceDirty();
    saveAuthFile(Save::account);
}

void LicensingBoundary::cancelPendingLink()
{
    model_.cancelLink();
    pendingUrl_.clear();
}

void LicensingBoundary::checkForUpdatesClicked()
{
    model_.checkForUpdates();
}

void LicensingBoundary::activateLicenseKey(const std::string& licenseKey)
{
    model_.activateLicense(licenseKey);
    publishGate();
    if (model_.consumePersistenceDirty())
        saveAuthFile(Save::answer);
}

void LicensingBoundary::deliverAuthStartReply(const HttpReply& reply)
{
    if (!reply.transportOk && reply.status == 0)
    {
        model_.onAuthStartReply(0, {});
        pendingUrl_.clear();
        return;
    }

    model_.onAuthStartReply(reply.status, reply.body);
    pendingUrl_ = model_.snapshot().verificationUrl;
}

void LicensingBoundary::deliverAuthPollReply(const HttpReply& reply)
{
    const auto wasSignedIn = isSignedIn(model_.snapshot());
    if (!reply.transportOk && reply.status == 0)
        return; // transport failure: keep the code and retry on the next tick

    model_.onAuthPollReply(reply.status, reply.body);
    if (!wasSignedIn && isSignedIn(model_.snapshot()))
    {
        (void) model_.consumePersistenceDirty();
        saveAuthFile(Save::account);
    }
    publishGate();
}

void LicensingBoundary::deliverEntitlementsReply(const HttpReply& reply)
{
    if (!reply.transportOk && reply.status == 0)
    {
        model_.applyCachedEntitlement(nowMs());
        publishGate();
        return;
    }

    model_.onEntitlementsReply(reply.status, reply.body, nowMs());
    if (model_.consumePersistenceDirty())
        saveAuthFile(Save::answer);
    publishGate();
}

void LicensingBoundary::deliverActivateLicenseReply(const HttpReply& reply)
{
    if (!reply.transportOk && reply.status == 0)
    {
        model_.onActivateLicenseReply(0, {}, nowMs());
        publishGate();
        return;
    }

    model_.onActivateLicenseReply(reply.status, reply.body, nowMs());
    if (model_.consumePersistenceDirty())
        saveAuthFile(Save::answer);
    publishGate();
}

bool LicensingBoundary::consumeVerificationUrl(std::string& url)
{
    if (pendingUrl_.empty())
    {
        if (model_.snapshot().verificationUrl.empty())
            return false;
        url = model_.snapshot().verificationUrl;
        pendingUrl_ = url;
    }

    url = pendingUrl_;
    pendingUrl_.clear();
    model_.clearVerificationUrl();
    return !url.empty();
}

// ---------------------------------------------------------- persistence
// What is kept is exactly what the contract needs to re-derive access: the
// opaque token, this installation's device id, and the last VERIFIED
// entitlement answer with the moment it arrived. The licence key itself is
// never written: the server binds the key to the account, and the slot is
// the entitlement.
void LicensingBoundary::saveAuthFile(Save what)
{
    if (authFile_.empty())
        return;

    // Every other instance writes this file too, also in another DAW.
    const platform::FileLock lock(authFile_);
    const auto onDisk = readObject(authFile_);
    // The account in the file is another instance's work unless it is still
    // the one this instance knows. A missing or damaged file is written whole.
    const bool accountIsNewer = onDisk.has_value() && accountPart(*onDisk) != knownAccount_;
    const bool writeAccount = !onDisk.has_value() || what == Save::account
        || (what == Save::answer && varText((*onDisk)["token"]) == knownToken_);

    // The trial budget is shared by every instance on this computer: never
    // write back more time than another instance already left on disk.
    auto trialRemaining = model_.snapshot().trialMs;
    auto trialExpired = model_.snapshot().trialExpired;
    if (onDisk.has_value())
    {
        const auto& storedRemaining = (*onDisk)["trial_remaining_ms"];
        if (isNumber(storedRemaining))
            trialRemaining = std::min(trialRemaining, storedRemaining.asDouble());
        if (flagAt(*onDisk, "trial_expired", false))
            trialExpired = true;
    }
    if (trialExpired || trialRemaining <= 0.0)
    {
        trialRemaining = 0.0;
        trialExpired = true;
    }
    if (trialExpired != model_.snapshot().trialExpired || trialRemaining < model_.snapshot().trialMs)
    {
        model_.restoreTrial(trialRemaining, trialExpired);
        publishGate();
    }

    const auto& cached = model_.cached();

    auto object = onDisk.value_or(platform::Json::object());
    if (writeAccount)
    {
        object.set("token", model_.token());
        object.set("display_name", model_.user());
        object.set("device_id", deviceId_);
        object.set("subscribed", cached.subscribed);
        object.set("plugin_entitled", cached.entitled);
        object.set("subscription_entitles", cached.subscriptionEntitles);
        object.set("license_entitles", cached.licenseEntitles);
        object.set("license_account_active", cached.licenseAccountActive);
        object.set("license_device_active", cached.licenseDeviceActive);
        object.set("license_status", cached.licenseStatus);
        object.set("devices_used", cached.devicesUsed);
        object.set("device_limit", cached.deviceLimit);
        object.set("verified_at", static_cast<std::int64_t>(model_.verifiedAtMs()));
    }
    object.set("trial_remaining_ms", static_cast<std::int64_t>(trialRemaining));
    object.set("trial_expired", trialExpired);
    const bool written = platform::writeFileAtomically(authFile_, object.dump());
    if (writeAccount && written)
    {
        knownAccount_ = accountPart(object);
        knownToken_ = model_.token();
    }
    // 0 = read it at the next check: another instance's account is waiting.
    authFileTimeMs_ = accountIsNewer && !writeAccount ? 0 : settledTime(platform::fileModificationTimeMs(authFile_));
}

void LicensingBoundary::readTrial(const platform::Json& stored)
{
    // The remaining trial budget. A file written before it was persisted
    // has none, and keeps the budget this model already holds.
    const auto& trialRemaining = stored["trial_remaining_ms"];
    if (isNumber(trialRemaining))
        model_.restoreTrial(trialRemaining.asDouble(), flagAt(stored, "trial_expired", false));
    else if (flagAt(stored, "trial_expired", false))
        model_.restoreTrial(0.0, true);
}

void LicensingBoundary::loadAuthFile()
{
    auto restoreDeviceId = [this](const std::string& stored)
    {
        // The device id is created ONCE and then kept. An id that is missing
        // or not the shape the backend accepts is replaced, so this install
        // can never present something the licence route would refuse.
        if (isDeviceIdFormat(stored))
        {
            deviceId_ = normalizeDeviceId(stored);
            return false;
        }

        deviceId_ = newDeviceId();
        return true;
    };

    const auto fileTime = authFile_.empty() ? 0 : platform::fileModificationTimeMs(authFile_);
    const auto document = readShared(authFile_);
    if (!document.has_value())
    {
        restoreDeviceId({});
        model_.loadToken({}, {}, {}, 0);
        saveAuthFile(Save::account);
        return;
    }

    const auto& parsed = *document;
    const auto deviceIdWasCreated = restoreDeviceId(varText(parsed["device_id"]));

    model_.loadToken(varText(parsed["token"]), varText(parsed["display_name"]), storedEntitlement(parsed),
                     static_cast<std::int64_t>(varNumber(parsed["verified_at"])));
    readTrial(parsed);
    authFileTimeMs_ = settledTime(fileTime);
    knownAccount_ = accountPart(parsed);
    knownToken_ = model_.token();

    if (deviceIdWasCreated)
        saveAuthFile(Save::account);
}
} // namespace chordengine::licensing
