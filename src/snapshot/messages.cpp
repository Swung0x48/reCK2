#include "world.hpp"
#include "../classes/access.hpp"

namespace reck2::snapshot {

namespace {

struct Message : CKMessage {
    static void transfer(CKMessage& m, Archive& io) {
        io(m.*&Message::m_MessageType, m.*&Message::m_Sender, m.*&Message::m_SendingType,
           m.*&Message::m_Recipient);
        auto*& params = m.*&Message::m_Parameters;
        int n = io.count(m.GetParameterCount());
        if (io.loading() && n) {
            params = new XObjectArray;
            params->Resize(n);
        }
        if (n) io.bytes(params->Begin(), n * sizeof(CK_ID));
    }
};

// Keep sharing between recipients without extending the life of a message.
// A held reference would defer the deletion of its temporary parameters.
struct Queue {
    CKContext& ck;
    Archive& io;
    std::vector<CKMessage*> seen;

    CKMessage* entry(CKMessage* msg) {
        int index = io.count(static_cast<int>(std::ranges::find(seen, msg) - seen.begin()));
        if (index == seen.size()) {
            if (io.loading()) msg = new CKMessage(&ck);
            Message::transfer(*msg, io);
            seen.push_back(msg);
        } else if (io.loading()) {
            msg = seen[index];
            msg->AddRef();
        }
        return msg;
    }
};

struct Recipient : CKBeObject {
    static void transfer(CKBeObject& b, Queue& queue) {
        auto& io = queue.io;
        auto*& list = b.*&Recipient::m_LastFrameMessages;
        int n = io.count(list ? list->Size() : 0);
        if (io.loading() && n && !list) list = new XArray<CKMessage*>;
        for (int i = 0; i < n; ++i) {
            if (io.loading()) list->PushBack(queue.entry(nullptr));
            else queue.entry((*list)[i]);
        }
    }
    static void clear(CKBeObject& b) { (b.*&Recipient::RemoveAllLastFrameMessage)(); }
};

struct Messages : CKMessageManager {
    static void temporary(CKMessageManager& m, Issues& issues) {
        auto check = [&](CKMessage* msg) {
            for (int i = 0; msg && i < msg->GetParameterCount(); ++i) {
                auto* p = msg->GetParameter(i);
                if (p && (p->GetObjectFlags() & CK_PARAMETEROUT_DELETEAFTERUSE))
                    issues.push_back({p, nullptr, "a message owns this temporary parameter"});
            }
        };
        for (auto* msg : m.*&Messages::m_ReceivedMsgThisFrame) check(msg);
        for (auto* object : m.*&Messages::m_LastFrameObjects) {
            auto* recipient = static_cast<CKBeObject*>(object);
            for (int i = 0; i < recipient->GetLastFrameMessageCount(); ++i)
                check(recipient->GetLastFrameMessage(i));
        }
    }

    static void transfer(CKMessageManager& m, Queue& queue) {
        auto& io = queue.io;
        for (int i = 0; i < m.GetMessageTypeCount(); ++i) {
            auto*& waiting = (m.*&Messages::m_MsgWaitingList)[i];
            int n = io.count(waiting ? waiting->Size() : 0);
            if (io.loading()) {
                if (n && !waiting) waiting = new CKWaitingObjectArray;
                if (waiting) waiting->Resize(n);
            }
            for (int k = 0; k < n; ++k) {
                auto& item = (*waiting)[k];
                io.object(queue.ck, item.m_BeObject);
                io.object(queue.ck, item.m_Behavior);
                io.object(queue.ck, item.m_Output);
            }
        }
        auto& received = m.*&Messages::m_ReceivedMsgThisFrame;
        int n = io.count(received.Size());
        if (io.loading()) {
            for (int i = 0; i < received.Size(); ++i) received[i]->Release();
            received.Resize(0);
        }
        for (int i = 0; i < n; ++i) {
            if (io.loading()) received.PushBack(queue.entry(nullptr));
            else queue.entry(received[i]);
        }
        // Nobody else has a message of the last frame.
        auto& recipients = m.*&Messages::m_LastFrameObjects;
        for (int i = 0; io.loading() && i < recipients.Size(); ++i) Recipient::clear(static_cast<CKBeObject&>(*recipients[i]));
        io.objects(queue.ck, recipients);
        for (int i = 0; i < recipients.Size(); ++i) Recipient::transfer(static_cast<CKBeObject&>(*recipients[i]), queue);
    }
};

}  // namespace

void temporary_parameters(CKContext& ck, Issues& issues) {
    Messages::temporary(*ck.GetMessageManager(), issues);
}

void message_layout(World& world, Archive& io) {
    auto& m = *world.ck.GetMessageManager();
    int n = io.count(m.GetMessageTypeCount());
    for (int i = 0; i < n; ++i) {
        auto name = m.GetMessageTypeName(i);
        int length = io.count(name ? static_cast<int>(std::strlen(name)) : 0);
        io.bytes(const_cast<char*>(name), length);
    }
}
World::Key message_layout_key(World& world) {
    return {own::Access::engine(&world.ck).message_names_changed + 1, CKQWORD(world.ck.GetMessageManager()->GetMessageTypeCount())};
}

void messages(World& world, Archive& io) {
    Queue queue{world.ck, io};
    Messages::transfer(*world.ck.GetMessageManager(), queue);
}

static void object_state(World& world, CK_ID key, const char* name, const EachStored& f) {
    const auto* state = own::Access::engine(&world.ck).object_states.find(key);
    f("the priority or waiting of " + label(key, name), state, sizeof(*state),
      {reinterpret_cast<const char*>(state), sizeof(*state)});
}

void object_states(World& world, const EachStored& f) {
    each<CKBeObject>(world.ck, CKCID_BEOBJECT, [&](CKBeObject& b) { object_state(world, b.GetID(), b.GetName(), f); });
}

void object_states(World& world, const Identity& who, const EachStored& f) {
    for (int c = 1; c < who.classes.size(); ++c) {
        if (c != CKCID_BEOBJECT && !CKIsChildClassOf(c, CKCID_BEOBJECT)) continue;
        const auto& list = *who.classes[c];
        for (size_t i = 0; i < list.ids.size(); ++i) object_state(world, list.ids[i], list.names[i]->c_str(), f);
    }
}

}  // namespace reck2::snapshot
