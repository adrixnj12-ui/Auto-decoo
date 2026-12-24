#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/ui/Notification.hpp>

using namespace geode::prelude;

static int intSetting(char const* key) {
    return static_cast<int>(Mod::get()->getSettingValue<int64_t>(key));
}

// Una pieza de deco en formato de nivel. La y guardada es la del editor menos 90.
static std::string piece(int id, CCPoint pos, float rot, float scale) {
    return fmt::format(
        "1,{},2,{:.1f},3,{:.1f},6,{:.1f},32,{:.2f},21,{},24,1,121,1;",
        id, pos.x, pos.y - 90.f, rot, scale, intSetting("color")
    );
}

class $modify(DecoEditorUI, EditorUI) {
    struct Fields {
        async::TaskHolder<web::WebResponse> listener;
        std::vector<CCPoint> blocks;
    };

    bool init(LevelEditorLayer* editor) {
        if (!EditorUI::init(editor)) return false;

        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});

        auto addButton = [&](char const* text, SEL_MenuHandler handler, float y) {
            auto sprite = ButtonSprite::create(text);
            sprite->setScale(0.5f);
            auto button = CCMenuItemSpriteExtra::create(sprite, this, handler);
            button->setPosition({75.f, y});
            menu->addChild(button);
        };
        addButton("Deco", menu_selector(DecoEditorUI::onNormal), win.height / 2 + 45.f);
        addButton("IA", menu_selector(DecoEditorUI::onAI), win.height / 2 + 15.f);
        addButton("Pieza", menu_selector(DecoEditorUI::onSave), win.height / 2 - 15.f);

        this->addChild(menu, 100);
        return true;
    }

    bool readSelection(size_t limit) {
        m_fields->blocks.clear();
        auto selected = this->getSelectedObjects();
        if (!selected || selected->count() == 0) {
            FLAlertLayer::create("Auto Deco", "Selecciona bloques primero.", "OK")->show();
            return false;
        }
        if (selected->count() > limit) {
            FLAlertLayer::create("Auto Deco", fmt::format("Selecciona {} objetos o menos.", limit), "OK")->show();
            return false;
        }
        for (auto obj : CCArrayExt<GameObject*>(selected)) {
            m_fields->blocks.push_back(obj->getPosition());
        }
        return true;
    }

    void place(std::string const& data) {
        if (data.empty()) return;
        m_editorLayer->createObjectsFromString(data, false, false);
        Notification::create("Deco lista (puedes deshacer)", NotificationIcon::Success)->show();
    }

    // Guarda como piezas A, B y C los objetos seleccionados, de izquierda a derecha.
    void onSave(CCObject*) {
        auto selected = this->getSelectedObjects();
        if (!selected || selected->count() == 0 || selected->count() > 3) {
            FLAlertLayer::create("Auto Deco", "Selecciona de 1 a 3 objetos de deco.", "OK")->show();
            return;
        }
        std::vector<GameObject*> objects;
        for (auto obj : CCArrayExt<GameObject*>(selected)) objects.push_back(obj);
        std::sort(objects.begin(), objects.end(), [](GameObject* l, GameObject* r) {
            return l->getPositionX() < r->getPositionX();
        });

        char const* keys[] = {"id-a", "id-b", "id-c"};
        std::string msg = "Piezas guardadas:";
        for (size_t i = 0; i < objects.size(); i++) {
            Mod::get()->setSettingValue<int64_t>(keys[i], objects[i]->m_objectID);
            msg += fmt::format(" {}={}", "ABC"[i], static_cast<int>(objects[i]->m_objectID));
        }
        Notification::create(msg, NotificationIcon::Success)->show();
    }

    void onNormal(CCObject*) {
        if (!this->readSelection(300)) return;

        auto style = Mod::get()->getSettingValue<std::string>("style");
        int a = intSetting("id-a"), b = intSetting("id-b"), c = intSetting("id-c");
        std::string data;
        int i = 0;

        for (auto const& p : m_fields->blocks) {
            if (style == "Neon") {
                data += piece(a, p, 0.f, 1.2f);
                data += piece(b, p + ccp(0.f, 15.f), 0.f, 1.f);
            }
            else if (style == "Moderno") {
                data += piece(b, p + ccp(0.f, 15.f), 0.f, 1.f);
                data += piece(b, p - ccp(0.f, 15.f), 180.f, 1.f);
                if (i % 3 == 0) data += piece(c, p, 0.f, 0.6f);
            }
            else {
                data += piece(c, p, (i % 4) * 90.f, 0.8f);
                if (i % 2 == 0) data += piece(a, p, 0.f, 0.8f);
            }
            i++;
        }
        this->place(data);
    }

    void onAI(CCObject*) {
        if (m_fields->listener.isPending()) {
            Notification::create("La IA sigue pensando", NotificationIcon::Info)->show();
            return;
        }
        auto key = Mod::get()->getSettingValue<std::string>("api-key");
        if (key.empty()) {
            FLAlertLayer::create("Auto Deco", "Pon tu clave de Gemini en los ajustes del mod.", "OK")->show();
            return;
        }
        if (!this->readSelection(80)) return;

        auto const& blocks = m_fields->blocks;
        std::string list;
        for (size_t i = 0; i < blocks.size(); i++) {
            list += fmt::format("{}:({:.0f},{:.0f}) ", i, blocks[i].x, blocks[i].y);
        }
        auto prompt = fmt::format(
            "Decora un nivel de Geometry Dash, estilo {}. Bloques de 30x30 (indice:(x,y)): {}. "
            "Piezas: a=brillo, b=linea de borde, c=detalle. Responde solo un array JSON de objetos "
            "con b (indice del bloque), p (\"a\",\"b\" o \"c\"), dx y dy (-30 a 30), "
            "r (rotacion en grados) y s (escala 0.3 a 1.5). Maximo 3 piezas por bloque.",
            Mod::get()->getSettingValue<std::string>("style"), list
        );

        matjson::Value part;
        part["text"] = prompt;
        matjson::Value content;
        content["parts"] = std::vector<matjson::Value>{ part };
        matjson::Value config;
        config["responseMimeType"] = "application/json";
        matjson::Value body;
        body["contents"] = std::vector<matjson::Value>{ content };
        body["generationConfig"] = config;

        auto req = web::WebRequest();
        req.header("x-goog-api-key", key);
        req.bodyJSON(body);
        req.timeout(asp::Duration::fromSecs(90));

        auto url = fmt::format(
            "https://generativelanguage.googleapis.com/v1beta/models/{}:generateContent",
            Mod::get()->getSettingValue<std::string>("model")
        );

        Notification::create("La IA esta decorando...", NotificationIcon::Loading)->show();
        m_fields->listener.spawn(req.post(url), [this](web::WebResponse res) {
            this->onResponse(std::move(res));
        });
    }

    void onResponse(web::WebResponse res) {
        auto fail = [](std::string const& msg) {
            FLAlertLayer::create("Auto Deco IA", msg, "OK")->show();
        };
        if (!res.ok()) {
            return fail(fmt::format("Error {}. Revisa internet, la clave, el modelo o el limite gratis.", res.code()));
        }
        auto json = res.json();
        if (!json) return fail("Respuesta no valida.");

        auto root = json.unwrap();
        auto text = root["candidates"][0]["content"]["parts"][0]["text"].asString();
        if (!text) return fail("La IA no devolvio texto.");

        auto parsed = matjson::parse(text.unwrap());
        if (!parsed) return fail("La IA devolvio un JSON roto. Intenta otra vez.");
        auto items = parsed.unwrap();
        if (!items.isArray()) return fail("Formato inesperado. Intenta otra vez.");

        auto const& blocks = m_fields->blocks;
        std::string data;
        size_t count = 0;
        for (auto& item : items) {
            if (count >= blocks.size() * 3) break;
            auto index = item["b"].asInt().unwrapOr(-1);
            if (index < 0 || index >= static_cast<int64_t>(blocks.size())) continue;

            auto kind = item["p"].asString().unwrapOr("a");
            int id = intSetting(kind == "b" ? "id-b" : kind == "c" ? "id-c" : "id-a");
            auto dx = std::clamp(static_cast<float>(item["dx"].asDouble().unwrapOr(0.0)), -30.f, 30.f);
            auto dy = std::clamp(static_cast<float>(item["dy"].asDouble().unwrapOr(0.0)), -30.f, 30.f);
            auto rot = static_cast<float>(item["r"].asDouble().unwrapOr(0.0));
            auto scale = std::clamp(static_cast<float>(item["s"].asDouble().unwrapOr(1.0)), 0.3f, 1.5f);

            data += piece(id, blocks[index] + ccp(dx, dy), rot, scale);
            count++;
        }
        if (data.empty()) return fail("La IA no propuso ninguna pieza.");
        this->place(data);
    }
};
