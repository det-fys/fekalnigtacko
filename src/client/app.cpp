#include "app.hpp"

#include <iostream>
#include <map>

#include "net/defs.hpp"
#include "net/outmessage.hpp"
#include "assets/asset_manager.hpp"
#include "gameview/worldview.hpp"
#include "gameview/utils.hpp"
#include "gui/loading_screen.hpp"
#include "utils/cvars.hpp"
#include "utils/keys.hpp"
#include "utils/chatcolors.hpp"
#include "net/client_local.hpp"
#include "net/server_local.hpp"
#include "server/server.hpp"
#include "server/server_cfg.hpp"
#include "db/db_memory.hpp"
#include "version.hpp"
#include "key_map.hpp"
#include "net/client_ws.hpp"
#include "im/utils.hpp"

#include <imgui.h>
#include <imgui_internal.h>

CVAR_CL(float, sensitivity, CV_SAVE, 0.5f);
CVAR_CL(float, volume, CV_SAVE, 0.2f, 0.0f);

CVAR_CL(uint8_t, app_autoconnect, CV_SAVE, 1, 0, 1);
CVAR_CL(uint8_t, app_autostartserver, CV_SAVE, 0, 0, 1);

CVAR_CL(uint8_t, app_showfps, CV_NONE, 1, 0, 1);
CVAR_CL(uint8_t, app_shownetstats, CV_NONE, 1, 0, 1);
CVAR_CL(uint8_t, app_showviewportsize, CV_SAVE, 0, 0, 1);

static const std::map<KeyCode, game::PlayerInputType> s_inputmap = {
	{ KEY_LMB, game::IN_ATTACK_PRIMARY },
	{ KEY_RMB, game::IN_ATTACK_SECONDARY },
    { KEY_W, game::IN_FORWARD },
    { KEY_S, game::IN_BACKWARD },
    { KEY_A, game::IN_LEFT },
    { KEY_D, game::IN_RIGHT },
    { KEY_SPACE, game::IN_JUMP },
    { KEY_LSHIFT, game::IN_SPRINT },
    { KEY_LCTRL, game::IN_CROUCH },
    { KEY_E, game::IN_USE },
    { KEY_Q, game::IN_HOLSTER },
    { KEY_R, game::IN_RELOAD },
    { KEY_LALT, game::IN_AIM_MODE },
	{ KEY_V, game::IN_CAMERA_MODE },
    { KEY_1, game::IN_WEAPON_1 },
    { KEY_2, game::IN_WEAPON_2 },
    { KEY_3, game::IN_WEAPON_3 },
    { KEY_4, game::IN_WEAPON_4 },
    { KEY_5, game::IN_WEAPON_5 },
    { KEY_6, game::IN_WEAPON_6 },
    { KEY_7, game::IN_WEAPON_7 },
    { KEY_8, game::IN_WEAPON_8 },
    { KEY_9, game::IN_WEAPON_9 },
    { KEY_0, game::IN_WEAPON_0 },
    { KEY_F3, game::IN_DEBUG1 },
    { KEY_F4, game::IN_DEBUG2 },
    { KEY_F5, game::IN_DEBUG3 },
    { KEY_F2, game::IN_MENU },
};

App::App() : gui_(time_, assets::AssetManager::GetInstance().Get<gui::Font>("comic32")), chat_(gui_, time_)
{
    std::cout << "Initializing App..." << std::endl;
    AddChatMessage("fekální gtačko " FEKAL_VERSION);


	chat_.SetOnInput([this](std::string msg) {
		ProcessChatInput(std::move(msg));
	});

	try
	{
		settings_.Load();
	}
	catch (const std::runtime_error& e)
	{
		AddChatMessagePrefix("Nastavení", "chyba při načítání: " + std::string(e.what()));
	}

	run_local_server_ = app_autostartserver.Get() > 0;
    if (run_local_server_)
    {
        AddChatMessage("poznámka: app_autostartserver = 1");
    }
}

void App::OnClientConnect()
{
    connected_ = true;
    connecting_ = false;

	session_ = std::make_unique<game::view::ClientSession>(*this);	
}

void App::OnClientMessage(std::string_view data)
{
	if (!session_)
		return;

	// record stats
	size_t s = data.size();
	++stat_msgs_;
	stat_msglen_total_ += s;
	stat_msglen_min_ = std::min(stat_msglen_min_, s);
	stat_msglen_max_ = std::max(stat_msglen_max_, s);

	net::InMessage msg(data.data(), data.size());
	if (!session_->ProcessMessage(msg))
	{
        std::cerr << "FAILED to process message!" << std::endl;
		local_error_ = true;
	}
}

void App::OnClientDisconnect()
{
	Disconnect();
}

void App::Draw(const gfx::DrawContext& ctx)
{
    gui_.Begin(ctx.viewport_size);

	// draw session
    if (session_)
    {
        session_->Draw(ctx, gui_);
    }

	if (ctx.pass != gfx::DRAW_PASS_MAIN)
        return;

    // loading screen
	if (assets_fetch_ && assets_fetch_->GetState() == fs::ArchiveFetchState::InProgress)
	{
		auto total_size = assets_fetch_->GetTotalSize();
		auto downloaded_size = assets_fetch_->GetDownloadedSize();

        std::string message = "získávání " + assets_fetch_->GetName() + ": " + std::to_string(downloaded_size) + " / " +
                              std::to_string(total_size) + " bajtů";

        int percent = 0;
		if (total_size > 0)
		{
            percent = static_cast<int>(downloaded_size * 100 / total_size);
		}

        gui::DrawLoadingScreen(gui_, percent, message);
	}
    else if (precache_ && !precache_->IsDone())
    {
		int percent = 0;
		if (precache_->GetNumItems() > 0)
		{
			percent = precache_->GetNumLoaded() * 100 / precache_->GetNumItems();
		}

        gui::DrawLoadingScreen(gui_, percent, "načítání...");
    }

    DrawStats();
    chat_.Draw();

    // draw menu
    if (menu_)
    {
        auto menu_size = menu_->MeasureSize();
        menu_->Draw(gui_, (glm::vec2(ctx.viewport_size) - menu_size) * 0.5f);
    }

    gui_.Render(ctx.dlist);
}

gfx::Environment App::GetSceneEnvironment()
{
    if (session_)
        return session_->GetEnv();

	gfx::Environment env{};
    env.clear_color = glm::vec3(0.06f);
    //float t = glm::abs(glm::sin(time_ * 0.5f));
    //env.clear_color = glm::mix(glm::vec3(0.2f, 0.15f, 0.0f) ,glm::vec3(0.05f) , t);
    return env;
}

float App::GetMapChunkSize()
{
    return session_ ? session_->GetMapChunkSize() : 1.0f;
}

void App::Frame()
{
	Update();
	Draw();
}

void App::Input(game::PlayerInputType in, bool pressed, bool repeated)
{
	if (in == game::IN_MENU && pressed)
	{
		ToggleMenu();
		return;
	}

	gui::MenuInput mi;
	if (menu_ && pressed && InputToMenuInput(in, mi))
	{
		menu_->Input(mi, time_);
		return;
	}

	if (session_)
		session_->Input(in, pressed, repeated);

}

void App::KeyInput(KeyCode key, bool pressed, int repeat)
{
    if (pressed)
    {
        if (chat_.KeyInput(key))
            return;

        if (key == KEY_F)
        {
            fullscreen_ = !fullscreen_;
            return;
        }

        if (key == KEY_F9)
        {
            SwitchDevMode();
            return;
        }

        // TODO: menu controls here
    }

    auto it = s_inputmap.find(key);
    if (it != s_inputmap.end())
    {
        Input(it->second, pressed, repeat > 0);
    }
}

void App::MouseMove(const glm::vec2& delta)
{
    auto sens = glm::mix(0.0005f, 0.0035f, sensitivity.Get());

    float delta_yaw = -delta.x * sens;
    float delta_pitch = -delta.y * sens;

    if (session_)
        session_->ProcessMouseMove(delta_yaw, delta_pitch);
}

void App::TextInput(std::string_view text)
{
	if (!chat_.IsWindowOpen())
		return;

	chat_.TextInput(text);
}

void App::AddChatMessagePrefix(const std::string& prefix, const std::string& text)
{
	AddChatMessage("^aaa[^ddd" + prefix + "^aaa]^r " + text);
}

void App::AddChatMessage(std::string text)
{
	chat_.AddMessage(std::move(text));
}

App::~App() {}

void App::Update()
{
    if (interface_)
        interface_->Poll();

	delta_time_ = time_ - prev_time_;
	prev_time_ = time_;

	if (delta_time_ < 0.0f)
	{
		delta_time_ = 0.0f; // Prevent negative delta time
	}
	else if (delta_time_ > 0.1f)
	{
		delta_time_ = 0.1f; // Cap delta time to avoid large jumps
	}

	UpdateVolume();
	UpdateState();
	UpdateSession();
	UpdateStats();
	chat_.Update();
	
	settings_.TrySave(time_);

	if (enable_dev_mode_)
	{
		ShowDevMode();
	}
}

void App::ShowDevMode()
{
    if (ImGui::BeginMainMenuBar())
    {
        if (ImGui::BeginMenu("Dev"))
        {
            if (ImGui::MenuItem("Exit dev mode", "F9"))
            {
                SwitchDevMode();
            }
            ImGui::EndMenu();
        }

        ImGui::EndMainMenuBar();
    }

    ImGuiDockNodeFlags dockspace_flags = ImGuiDockNodeFlags_None;
    ImGuiWindowFlags window_flags = ImGuiWindowFlags_NoDocking;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    window_flags |=
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove;
    window_flags |= ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::Begin("Dockspace Window", nullptr, window_flags);
    ImGui::PopStyleVar(3);

	auto dockspace_id = ImGui::GetID("Main Dockspace");

    if (ImGui::BeginMainMenuBar())
    {
        if (ImGui::BeginMenu("View"))
        {
            if (ImGui::MenuItem("Reset layout"))
            {
                ImGui::DockBuilderRemoveNode(dockspace_id); // Clear existing layout
            }

            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Windows"))
        {
            ImGui::MenuItem("App Viewport", nullptr, &dev_mode_->show_app_viewport);
            ImGui::MenuItem("Map Editor", nullptr, &dev_mode_->show_map_edit);
            ImGui::Separator();
            ImGui::MenuItem("ImGui Demo", nullptr, &dev_mode_->show_imgui_demo);

            ImGui::EndMenu();
        }

        ImGui::EndMainMenuBar();
    }

    // check key shortcuts
    if (ImGui::IsKeyPressed(ImGuiKey_F9) && !dev_mode_first_frame_)
    {
        SwitchDevMode();
    }

	if (!ImGui::DockBuilderGetNode(dockspace_id))
    {
        ImGui::DockBuilderRemoveNode(dockspace_id); // Clear existing layout
        ImGui::DockBuilderAddNode(dockspace_id, dockspace_flags | ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->WorkSize);

		ImGuiID dock_main_id = dockspace_id;
        ImGuiID dock_right_id =
            ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Right, 0.25f, nullptr, &dock_main_id);

		ImGui::DockBuilderDockWindow("App Viewport", dock_main_id);
        ImGui::DockBuilderDockWindow("Map Editor", dock_main_id);
        ImGui::DockBuilderDockWindow("Dear ImGui Demo", dock_right_id);

		ImGui::DockBuilderFinish(dockspace_id);
    }

	ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f), dockspace_flags);
    ImGui::End();

	if (dev_mode_->show_imgui_demo)
	{
		ImGui::ShowDemoWindow(&dev_mode_->show_imgui_demo);
	}


	if (dev_mode_->show_map_edit)
    {
		// init on first show
		if (!dev_mode_->map_edit)
		{
            dev_mode_->map_edit.emplace();
		}

        dev_mode_->map_edit->Show(&dev_mode_->show_map_edit);
    }

	if (dev_mode_->show_app_viewport)
    {
        dev_mode_->app_viewport.Show(&dev_mode_->show_app_viewport);
    }


	dev_mode_first_frame_ = false;
}

void App::Draw()
{
	// in dev mode app is drawn to a custom viewport
	if (!enable_dev_mode_)
    {
        gfx::Renderer::GetInstance().Draw(*this, GetCameraParams());
    }
	else
	{
        struct DummyScene : public gfx::Scene
        {
            virtual void Draw(const gfx::DrawContext& ctx) override {}
            virtual gfx::Environment GetSceneEnvironment() override { return {}; }
            virtual float GetMapChunkSize() override { return 100.0f; }
        };

		DummyScene scene{};
		gfx::Renderer::GetInstance().Draw(scene, {});
	}

	++stat_frames_;
}

gfx::CameraParams App::GetCameraParams() const
{
    if (session_)
    {
        return session_->GetCameraParams();
    }

	return {};
}

void App::SwitchDevMode()
{
    enable_dev_mode_ = !enable_dev_mode_;
	
	if (enable_dev_mode_)
    {
		// first time open
		if (!dev_mode_)
		{
			dev_mode_.emplace(*this);
		}

		dev_mode_first_frame_ = true;
    }
}

void App::UpdateVolume()
{
	if (!volume.IsModified())
		return;

	
	audiomaster_.SetMasterVolume(4.0f * volume.Get());
	volume.ClearModified();
}

void App::UpdateSession()
{
	if (!session_)
		return;

	game::view::UpdateInfo updinfo;
	updinfo.time = time_;
	updinfo.delta_time = delta_time_;
	session_->Update(updinfo);

	if (connected_ && interface_)
	{
		auto msg = session_->GetMsg();
		if (!msg.empty())
		{
			std::string_view data(msg.data(), msg.size_bytes());
			interface_->Send(data);
		}

		session_->ResetMsg();
	}
}

void App::UpdateStats()
{
	if (time_ < stats_time_ + 1.0f)
		return;

	stats_time_ = time_;

	fps_text_.clear();
	fps_text_ += COL_VALUE;
	fps_text_ += std::to_string(stat_frames_);
	fps_text_ += COL_LABEL " fps";

	if (stat_msgs_ > 0)
	{
		msglen_text_ = COL_LABEL "net: n=" COL_VALUE;
		msglen_text_ += std::to_string(stat_msgs_);
		msglen_text_ += COL_LABEL " min=" COL_VALUE;
		msglen_text_ += std::to_string(stat_msglen_min_);
		msglen_text_ += COL_LABEL " max=" COL_VALUE;
		msglen_text_ += std::to_string(stat_msglen_max_);
		msglen_text_ += COL_LABEL " total=" COL_VALUE;
		msglen_text_ += std::to_string(stat_msglen_total_);
	}

    stat_frames_ = 0;
    stat_msgs_ = 0;
    stat_msglen_total_ = 0;
    stat_msglen_min_ = SIZE_MAX;
    stat_msglen_max_ = 0;
}

void App::DrawStats()
{
	auto& viewport_size = gui_.GetViewportSize();
	glm::vec2 pos(viewport_size.x - 5.0f, 5.0f);
	if (app_showfps.Get() > 0)
	{
		gui_.DrawTextAligned(fps_text_, pos, glm::vec2(-1.0f, 0.0f), 0xFFFFFFFF, 0.8f);
		pos.x -= 100.0f;
	}

	if (app_shownetstats.Get() > 0)
	{
		gui_.DrawTextAligned(msglen_text_, pos, glm::vec2(-1.0f, 0.0f), 0xFFFFFFFF, 0.8f);
	}
	
	if (app_showviewportsize.Get() > 0)
	{
        auto viewport_size = glm::ivec2(gui_.GetRealViewportSize());
		pos.y += 30.0f;
		std::string text = "^f70" + std::to_string(viewport_size.x) + "x" + std::to_string(viewport_size.y);
		gui_.DrawTextAligned(text, pos, glm::vec2(-1.0f, 0.0f));
	}
}

void App::Connect()
{
	connecting_ = true;
	connected_ = false;

	interface_ = std::make_unique<net::WSClientInterface>(*this, url_);
}

void App::ConnectLocal()
{
	auto channel_pair = std::make_shared<net::LocalChannelPair>();

    server_thread_ = std::jthread([channel_pair] {
		std::cout << "Launching local server..." << std::endl;

		try 
		{
            sv::LoadCfg("server_local.cfg");
		
			// setup game
			game::GameInfo g_info{};
            g_info.db = std::make_unique<db::MemoryGameDatabase>();
            auto game = std::make_unique<game::Game>(std::move(g_info));

			// setup server
			sv::ServerInfo sv_info{};
            sv_info.iface = std::make_unique<net::LocalServerInterface>(channel_pair);
            sv_info.game = std::move(game);
			sv::Server server(std::move(sv_info));

			// run server
			server.Run();
		}
		catch (const std::exception& e)
		{
            std::cout << "LOCAL SERVER ERROR: " << e.what() << std::endl;
        }
	});

	connecting_ = true;
	connected_ = false;

    interface_ = std::make_unique<net::LocalClientInterface>(*this, channel_pair);
}

void App::Disconnect() 
{
	connected_ = false;
    connecting_ = false;
	interface_.reset();
	session_.reset();

	if (server_thread_.joinable())
	{
		server_thread_.join();
	}
}

void App::UpdateState()
{
	auto new_state = CheckStateTransition();
	if (new_state == state_)
		return;

	EnterState(new_state);
}

void App::EnterState(AppState state)
{
	std::cout << "Entering app state " << std::to_string(state) << std::endl;

	state_ = state;
	state_time_ = time_;

	switch (state)
	{
	case APP_STATE_INIT:
		break;

	case APP_STATE_FETCHING_ASSETS:
        assets_fetch_.emplace("game.tsrp");
		break;

	case APP_STATE_LOADING:
        precache_.emplace("data/precache");
		break;

	case APP_STATE_IDLE:
        if (app_autoconnect.Get() > 0 && !run_local_server_)
        {
            connect_ = true;
        }
		break;

	case APP_STATE_CONNECT:
	    AddChatMessagePrefix("WebSocket", "připojování na " + url_);
		Connect();
		break;

	case APP_STATE_CONNECTED:
		AddChatMessagePrefix("WebSocket", COL_SUCCESS "připojeno");
		break;

	case APP_STATE_DISCONNECT:
		Disconnect();
		AddChatMessagePrefix("WebSocket", "vodpojeno");
		break;

	case APP_STATE_DISCONNECTED:
		Disconnect();
		AddChatMessagePrefix("WebSocket", COL_ERROR "spojení je píči");
		//AddChatMessagePrefix("WebSocket", "další pokus za 10 s");
        connect_ = false;
		break;

	case APP_STATE_CONNECT_LOCAL:
		connect_ = false;
		AddChatMessage("připojování na lokální servr");
		ConnectLocal();
		break;

	case APP_STATE_CONNECTED_LOCAL:
		AddChatMessage(COL_SUCCESS "připojeno");
		session_ = std::make_unique<game::view::ClientSession>(*this);	
		break;

	case APP_STATE_DISCONNECT_LOCAL:
		Disconnect();
		run_local_server_ = false;
		AddChatMessage("vodpojeno");
		break;

	case APP_STATE_DISCONNECTED_LOCAL:
		Disconnect();
		run_local_server_ = false;
		break;

	case APP_STATE_ERROR:
		break;

	default:
		break;
	}
}

AppState App::CheckStateTransition()
{
	switch (state_)
	{
	case APP_STATE_INIT:
        return APP_STATE_FETCHING_ASSETS;
	
	case APP_STATE_FETCHING_ASSETS:
		// failure
		if (assets_fetch_->GetState() == fs::ArchiveFetchState::Failed)
		{
			std::cerr << "Failed to fetch assets: " << assets_fetch_->GetError() << std::endl;
            AddChatMessage(COL_ERROR "chyba při získávání assetů: " + assets_fetch_->GetError());
			assets_fetch_.reset();
			return APP_STATE_ERROR;
		}

		// completed
		if (assets_fetch_->GetState() == fs::ArchiveFetchState::Completed)
		{
			std::cout << "Assets fetched successfully, loading..." << std::endl;
			assets_fetch_.reset();
			return APP_STATE_LOADING;
		}

		return APP_STATE_FETCHING_ASSETS;

	case APP_STATE_LOADING:
		if (precache_->IsDone())
		{
			return APP_STATE_IDLE;
		}

		precache_->LoadNext();

		return APP_STATE_LOADING;

	case APP_STATE_IDLE:
        if (run_local_server_)
            return APP_STATE_CONNECT_LOCAL;

		if (connect_)
            return APP_STATE_CONNECT;

		return APP_STATE_IDLE;

	case APP_STATE_CONNECT:
		if (run_local_server_ || !connect_)
			return APP_STATE_DISCONNECT;

		if (connected_)
			return APP_STATE_CONNECTED;

		if (!connecting_)
			return APP_STATE_DISCONNECTED;

		return APP_STATE_CONNECT;

	case APP_STATE_CONNECTED:
		if (run_local_server_ || !connect_)
			return APP_STATE_DISCONNECT;

		if (!connected_)
			return APP_STATE_DISCONNECTED;

		return APP_STATE_CONNECTED;

	case APP_STATE_DISCONNECT:
		return APP_STATE_IDLE;

	case APP_STATE_DISCONNECTED:
		if (run_local_server_ || connect_)
			return APP_STATE_IDLE;

		if (GetCurrentStateDuration() >= 10.0f)
			return APP_STATE_IDLE;

		return APP_STATE_DISCONNECTED;

	case APP_STATE_CONNECT_LOCAL:
		if (!run_local_server_ || connect_)
			return APP_STATE_DISCONNECT_LOCAL;

		if (connected_)
			return APP_STATE_CONNECTED_LOCAL;

		if (!connecting_)
			return APP_STATE_DISCONNECTED_LOCAL;

		return APP_STATE_CONNECT_LOCAL;

	case APP_STATE_CONNECTED_LOCAL:
		if (!run_local_server_ || connect_)
			return APP_STATE_DISCONNECT_LOCAL;

		if (!connected_)
			return APP_STATE_DISCONNECTED_LOCAL;

		return APP_STATE_CONNECTED_LOCAL;

	case APP_STATE_DISCONNECT_LOCAL:
		return APP_STATE_IDLE;

	case APP_STATE_DISCONNECTED_LOCAL:
		if (GetCurrentStateDuration() >= 1.0f)
			return APP_STATE_IDLE;

		return APP_STATE_DISCONNECTED_LOCAL;

	case APP_STATE_ERROR:
		return APP_STATE_ERROR;

	default:
		return state_;
	}
}

void App::ProcessChatInput(std::string input)
{
	std::string_view line = input;
	
	if (line.empty())
		return;

	if (line[0] == '\\')
	{
		// local command
		line.remove_prefix(1);		
		ProcessLocalCommand(line);
		return;
	}

	if (!session_)
	{
		chat_.AddMessage(COL_ERROR "nejsi připojen");
		return;
	}

	session_->ChatInput(line);
}

void App::ProcessLocalCommand(std::string_view line)
{
	CmdLineStream iss(line);

	if (iss.Eol())
		return;

	try
	{
		std::string cmd;
		iss >> cmd;

		if (cmd.empty())
			return;

		if (cmd == "set")
		{
			ProcessSetCmd(iss);
		}
		else if (cmd == "server")
		{
			ProcessServerCmd(iss);
		}
		else if (cmd == "connect")
		{
            ProcessConnectOrDisconnectCmd(iss, true);
		}
		else if (cmd == "disconnect")
		{
            ProcessConnectOrDisconnectCmd(iss, false);
		}
		else
		{
			throw std::runtime_error("neznámej příkaz: " + cmd);
		}
    }
    catch (const std::exception& e)
    {
		chat_.AddMessage(COL_ERROR "chyba: " + std::string(e.what()));
	}
}

void App::ProcessSetCmd(CmdLineStream& line)
{
    auto& registry = CVarRegistry::GetClientInstance();

	if (line.Eol())
	{
		// no args - list cvars

        registry.ProcessCVars([this](CVarBase& cvar) {
            chat_.AddMessage(COL_LABEL + cvar.GetName() + "^r=" COL_VALUE + cvar.GetString());
            return false;
        });
	
		return;
	}

	std::string cvar_name;
	line >> cvar_name;

	auto& cvar = registry.GetCVar(cvar_name);

	if (line.Eol())
	{
		// no value - only print current
        chat_.AddMessage(COL_LABEL + cvar_name + "^r=" COL_VALUE + cvar.GetString());
        return;
	}

	std::string val;
	line >> val;

	cvar.SetString(val);

	chat_.AddMessage(COL_LABEL + cvar_name + "^r nastaveno na " COL_VALUE + cvar.GetString());
}

void App::ProcessServerCmd(CmdLineStream& line)
{
	std::string server_cmd;
	line >> server_cmd;

	if (server_cmd == "start")
	{
        ChangeLocalServerState(true);
	}
	else if (server_cmd == "stop")
	{
        ChangeLocalServerState(false);
	}
	else
	{
		throw std::runtime_error("start nebo stop");
	}
}

void App::ProcessConnectOrDisconnectCmd(CmdLineStream& line, bool connect)
{
    ChangeConnectState(connect);
}

void App::ChangeLocalServerState(bool run)
{
    if (run == run_local_server_)
    {
        AddChatMessage(COL_ERROR "tak už to je");
        return;
    }

	run_local_server_ = run;

    AddChatMessage(COL_SUCCESS "ok");
}

void App::ChangeConnectState(bool connect)
{
    if (connect == connect_)
    {
        AddChatMessage(COL_ERROR "tak už to je");
        return;
    }

    connect_ = connect;
    AddChatMessage(COL_SUCCESS "ok");
}

void App::ToggleMenu()
{
	if (menu_)
	{
        menu_.reset();
        return;
	}

    menu_ = std::make_unique<gui::Menu>();

    menu_->SetTitle("fekální gtačko " FEKAL_VERSION);
    
	auto& settings_btn = menu_->Add<gui::ButtonMenuItem>("nastavení");
    settings_btn.SetCentered(true);
	settings_btn.SetClickCallback([this] { OpenSettings(); });

	// connect controls
    auto& connect_btn = menu_->Add<gui::ButtonMenuItem>(connect_ ? "odpojit se ze serveru" : "připojit se na server");
    connect_btn.SetCentered(true);
	connect_btn.SetClickCallback([this, connect = connect_] {
        menu_.reset();
        ChangeConnectState(!connect);
    });

    // local server controls
    auto& local_server_btn =
        menu_->Add<gui::ButtonMenuItem>(run_local_server_ ? "zastavit lokální server" : "spustit lokální server");
    local_server_btn.SetCentered(true);
    local_server_btn.SetClickCallback([this, run_local_server = run_local_server_] {
        menu_.reset();
        ChangeLocalServerState(!run_local_server);
    });

    auto& close_btn = menu_->Add<gui::ButtonMenuItem>("zavřít");
    close_btn.SetCentered(true);
    close_btn.SetClickCallback([this] { menu_.reset(); });
}

namespace
{

void AddSlider(gui::Menu& menu, std::string text, int& value, int min, int max, std::function<void()> changed)
{
    auto& slider = menu.Add<gui::SelectMenuItem>(std::move(text));
    auto on_switch = [&slider, &value, min, max, changed](int v) {
        auto new_val = glm::clamp(value + v, min, max);
        bool change = new_val != value;
        value = new_val;

        slider.SetSelectionText(std::to_string(value) + " %");
        changed();
        return change;
    };

    slider.SetSwitchCallback(on_switch);
    on_switch(0);
}

void CreatePercentSlider(gui::Menu& menu, std::string text, const std::string& cvar_name, float max)
{
    auto cvar = dynamic_cast<CVar<float>*>(&CVarRegistry::GetClientInstance().GetCVar(cvar_name));
    if (!cvar)
        return; // not float cvar

    float current_value = cvar->Get();
    int percent = glm::clamp(static_cast<int>(glm::round(current_value * 100.0f / max)), 0, 100);

    auto& slider = menu.Add<gui::SelectMenuItem>(std::move(text));
    slider.SetSelectionText(std::to_string(percent) + " %");

    slider.SetSwitchCallback([&slider, cvar, max, percent](int v) mutable {
        if (v == 0 || (percent <= 0 && v < 0) || (percent >= 100 && v > 0))
            return false;

        percent += v;
        cvar->Set(static_cast<float>(percent) * 0.01f * max);
        slider.SetSelectionText(std::to_string(percent) + " %");
		return true;
	});
}

void CreateSettingSwitch(gui::Menu& menu, std::string text, const std::string& cvar_name, int min_val, int max_val,
                         const char* const* options)
{
    auto& cvar = CVarRegistry::GetClientInstance().GetCVar(cvar_name);
    auto current_val_str = cvar.GetString();
    int current_value = std::stoi(current_val_str);
    current_value = glm::clamp(current_value, min_val, max_val);

    auto& switcher = menu.Add<gui::SelectMenuItem>(std::move(text));
    switcher.SetSelectionText(options[current_value - min_val]);

    switcher.SetSwitchCallback([&switcher, &cvar, current_value, min_val, max_val, options](int v) mutable {
        if (v == 0 || (current_value <= min_val && v < 0) || (current_value >= max_val && v > 0))
            return false;

        current_value += v;
        cvar.SetString(std::to_string(current_value));
        switcher.SetSelectionText(options[current_value - min_val]);
        return true;
    });
}

} // namespace

void App::OpenSettings()
{
    menu_ = std::make_unique<gui::Menu>();
    menu_->SetTitle("nastavení");

    CreatePercentSlider(*menu_, "jak moc to řve", "volume", 1.0f);
    CreatePercentSlider(*menu_, "agresivita krysy", "sensitivity", 1.0f);

	static const char* const numbers[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10"};

	// graphics settings
    if (!gfx::Renderer::IsGL())
	{
        static const char* const shadow_res_options[] = {
			"bagetní (256)",
            "ne absolutní bída (512)",
            "normální (1024)",
            "vysoký (2048)",
            "mám nadbytek VRAM (4096)",
		};
        CreateSettingSwitch(*menu_, "rozlišení stínů ze slunce", "r_csm_resolution", 0, 4, shadow_res_options);
        CreateSettingSwitch(*menu_, "počet splitů stínů ze slunce", "r_csm_cascades", 0, 4, numbers);

        CreateSettingSwitch(*menu_, "rozlišení stínů světel", "r_shadow_resolution", 0, 4, shadow_res_options);
        CreateSettingSwitch(*menu_, "max počet stínů světel", "r_shadow_count", 0, 8, numbers);

		static const char* const shadow_quality_options[] = {
			"linear", 
			"PCF 2x2",
            "PCF 3x3",
            "IGN",
        };
        CreateSettingSwitch(*menu_, "kvalita stínů", "r_shadow_quality", 0, 3, shadow_quality_options);
	}

	// chunk settings
    static const char* const render_distance_options[] = {
        "žádnej (0 m)",
        "slepota (500 m LOD2)",
        "velmi bída (500 m LOD1+)",
        "dost bída (800 m LOD1+)",
        "bída (1 km)",
        "normální (1,5 km)",
        "vyšší (2 km)",
        "vysokej (3 km)",
        "nejvyšší (5 km)",
    };
    CreateSettingSwitch(*menu_, "render distance chunků", "wv_chunk_distance", 0, 8, render_distance_options);

    auto& ok = menu_->Add<gui::ButtonMenuItem>("0k");
    ok.SetCentered(true);
    ok.SetClickCallback([this] { menu_.reset(); });
}

AppViewport::AppViewport(App& app) : Super("App Viewport"), app_(app) {}

void AppViewport::Update()
{
    auto& io = ImGui::GetIO();

    if (IsActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Right))
    {
        app_.MouseMove(im::VecFromImGui(io.MouseDelta));
    }

    if (IsHovered())
    {
        for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key)
        {
            ImGuiKey key_enum = (ImGuiKey)key;

            if (key_enum == ImGuiKey_F9)
            {
                continue;
            }

            bool pressed = ImGui::IsKeyPressed(key_enum, false);
            bool released = ImGui::IsKeyReleased(key_enum);

            if (pressed || released)
            {
                auto keycode = GetKeyCodeFromImGuiKey(key_enum);
                if (keycode != KEY_NONE)
                {
                    app_.KeyInput(keycode, pressed, 0);
                }
            }
        }
    }

}

void AppViewport::Draw(ImDrawList& draw_list)
{
    scene_view_.Draw(draw_list, im::VecToImGui(GetCanvasP0()), im::VecToImGui(GetCanvasSize()), app_,
                     app_.GetCameraParams());
}
