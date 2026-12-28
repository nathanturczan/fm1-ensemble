// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 fm1-ensemble contributors
//
// Where the rooms come from: Scale Navigator's ensembles, read as an anonymous guest, the way tools/room_bridge.py
// and strudel-scalenav read them. Nothing is ever written. A room is listened to (it tells this page when it
// changes, so a hover that lasts a moment is not missed); if listening fails, it is asked once a second, as the
// Python does. The Firebase modules are in vendor/ (see vendor/README.md), so the page loads nothing from elsewhere
// but the rooms themselves.
import { initializeApp } from "./vendor/firebase-app.js";
import { getAuth, signInAnonymously } from "./vendor/firebase-auth.js";
import { getFirestore, doc, getDoc, onSnapshot, collection, query, orderBy, limit, getDocs } from "./vendor/firebase-firestore.js";
import { slug, listedFrom } from "./snstate.js";

// Scale Navigator's public web client configuration (the one tools/room_bridge.py and strudel-scalenav carry).
const CONFIG = { apiKey: "AIzaSyBiTTX24mBjypGdel2ARBx0UUvFQEaRDf4", authDomain: "scale-navigator-ensemble.firebaseapp.com",
                 projectId: "scale-navigator-ensemble" };
const REST = `https://firestore.googleapis.com/v1/projects/${CONFIG.projectId}/databases/(default)/documents/rooms/`;

// A Firestore REST value as a plain one.
function plain(v) {
  if ("mapValue" in v) return Object.fromEntries(Object.entries(v.mapValue.fields || {}).map(([k, x]) => [k, plain(x)]));
  if ("arrayValue" in v) return (v.arrayValue.values || []).map(plain);
  if ("integerValue" in v) return Number(v.integerValue);
  if ("nullValue" in v) return null;
  return Object.values(v)[0];
}

export async function openRooms() {
  const app = initializeApp(CONFIG), auth = getAuth(app);
  await auth.authStateReady();
  if (!auth.currentUser) await signInAnonymously(auth);     // kept by the browser: the same guest each time
  const db = getFirestore(app);
  const at = (id) => doc(db, "rooms", id);

  return {
    // The ensemble meant by what was typed: its id as given, else the id the Dashboard makes from its name.
    async find(text) {
      for (const id of [text.trim(), slug(text.trim())]) {
        if (!id || id.includes("/")) continue;
        const snap = await getDoc(at(id));
        if (snap.exists()) return { id, name: typeof snap.get("roomName") === "string" ? snap.get("roomName") : id };
      }
      return null;
    },

    // onData(fields, or null if the room is gone) now and at every change; onHow("listening" | "asking") says which
    // way it is read. -> a function that stops it.
    watch(id, onData, onHow = () => {}) {
      let timer = null, off = null, stopped = false;
      const ask = async () => {
        try {
          const r = await fetch(REST + encodeURIComponent(id), { headers: { Authorization: "Bearer " + (await auth.currentUser.getIdToken()) } });
          if (stopped) return;
          if (r.status === 404) onData(null);
          else if (r.ok) onData(Object.fromEntries(Object.entries((await r.json()).fields || {}).map(([k, v]) => [k, plain(v)])));
        } catch (_) { /* no connection: the FM-1s keep the last harmony */ }
      };
      off = onSnapshot(at(id), (snap) => { onHow("listening"); onData(snap.exists() ? snap.data() : null); }, () => {
        if (stopped || timer) return;
        onHow("asking");
        ask();
        timer = setInterval(ask, 1000);
      });
      return () => { stopped = true; if (off) off(); if (timer) clearInterval(timer); };
    },

    // [[id, name]]: the ensembles anyone may join, as an FM-1's SEL lists them.
    async list() {
      const snap = await getDocs(query(collection(db, "rooms"), orderBy("createdAt", "desc"), limit(200)));
      return listedFrom(snap.docs.map((d) => ({ id: d.id, roomName: d.get("roomName"), roomType: d.get("roomType") })));
    },
  };
}
