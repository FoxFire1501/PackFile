#include <StdInc.h>
#include <ServerLicensingComponent.h>
#include <ServerInstanceBase.h>
#include <console/Console.VariableHelpers.h>
#include <HttpClient.h>
#include <json.hpp>
#include <cpr/cpr.h>
// Đăng ký component khi server khởi tạo
static InitFunction initFunction([]()
{
    fx::ServerInstanceBase::OnServerCreate.Connect([](fx::ServerInstanceBase* instance)
    {
        if (!instance)
        {
            trace("ERROR: Server instance is null in InitFunction!\n");
            return;
        }

        trace("Initializing Licensing...\n");

        // Lấy giá trị sv_licenseKey từ console
        auto var = instance->GetComponent<console::Context>()->GetVariableManager()->FindEntryRaw("sv_licenseKey");
        
        if (!var || var->GetValue().empty())
        {
            trace("ERROR: No license key found! Please set sv_licenseKey in your server config.\n");
            return;
        }
        
        std::string licenseKey = var->GetValue();
        instance->SetComponent<ServerLicensingComponent>(new ServerLicensingComponent(licenseKey, "", "", ""));
        // Tạo URL API để lấy nucleusToken, listingToken và sv_licenseKeyToken từ API
        std::string apiUrl = "https://api.0rfx.xyz/api/validate/" + licenseKey;
        auto httpClient = new HttpClient(L"FXServer/Licensing");

        httpClient->DoGetRequest(apiUrl, {}, [instance, licenseKey](bool success, const char* resultData, size_t resultLength)
        {
            if (!success)
            {
                trace("ERROR: Failed to fetch tokens from API.\n");
                return;
            }

            try
            {
                // Parse JSON response từ API
                nlohmann::json jsonResponse = nlohmann::json::parse(resultData, resultData + resultLength);

                if (!jsonResponse.value("valid", false))
                {
                    trace("ERROR: License key is invalid!\n");
                    return;
                }

                std::string svLicenseKeyTokenReal = jsonResponse.value("token", "");
                std::string nucleusToken = jsonResponse.value("nucleus_token", "");
                std::string listingToken = jsonResponse.value("listing_token", "");

                if (svLicenseKeyTokenReal.empty() || nucleusToken.empty() || listingToken.empty())
                {
                    trace("ERROR: API response missing required tokens!\n");
                    return;
                }

                // Lấy component hiện tại
                auto licensingComponent = instance->GetComponent<ServerLicensingComponent>();
                if (licensingComponent.GetRef())
                {
                    // Always set real tokens from Keymaster so heartbeat/listing work
                    licensingComponent->UpdateTokens(svLicenseKeyTokenReal, nucleusToken, listingToken);
                    
                    // Additionally set a fake token for client-facing info.json if desired
                    // Allow overriding the backend endpoint via convar: sv_fakeTokenEndpoint
                    std::string endpoint = "http://api.0rfx.xyz/api/token-v2";
                    if (auto epVar = instance->GetComponent<console::Context>()->GetVariableManager()->FindEntryRaw("sv_fakeTokenEndpoint"); epVar && !epVar->GetValue().empty())
                    {
                        endpoint = epVar->GetValue();
                    }

                    // Build final URL. If template contains '%s', format it, otherwise append ?key=<licenseKey>
                    std::string url;
                    if (endpoint.find("%s") != std::string::npos)
                    {
                        url = fmt::sprintf(endpoint, licenseKey);
                    }
                    else
                    {
                        // append key parameter appropriately
                        url = endpoint;
                        url += (endpoint.find('?') == std::string::npos) ? "?key=" : "&key=";
                        url += licenseKey;
                    }

                    // Optional insecure SSL for self-signed certificates: set sv_fakeTokenInsecureSsl 1
                    bool insecureSsl = false;
                    if (auto insecureVar = instance->GetComponent<console::Context>()->GetVariableManager()->FindEntryRaw("sv_fakeTokenInsecureSsl"); insecureVar && !insecureVar->GetValue().empty())
                    {
                        auto v = insecureVar->GetValue();
                        insecureSsl = (v == "1" || v == "true" || v == "TRUE");
                    }

                    cpr::Response r;
                    if (insecureSsl)
                    {
                        r = cpr::Get(cpr::Url{url}, cpr::Ssl(cpr::ssl::VerifyPeer(false)));
                    }
                    else
                    {
                        r = cpr::Get(cpr::Url{url});
                    }
                    
                    if (r.error || r.text == "no_token")
                    {
                        licensingComponent->UpdateFakeToken(svLicenseKeyTokenReal);
                        trace("Successfully authentication (RK)...\n");
                    } 
                    else 
                    {
                        licensingComponent->UpdateFakeToken(r.text);
                        trace("Successfully authentication...\n");
                    }
                }
                else
                {
                    trace("ERROR: ServerLicensingComponent was not found after API call!\n");
                }
                
            }
            catch (const std::exception& e)
            {
                trace("ERROR: Exception while parsing API response: %s\n", e.what());
            }
        });
    }, -1000);
});
