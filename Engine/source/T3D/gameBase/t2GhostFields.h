#ifndef _T2GHOSTFIELDS_H_
#define _T2GHOSTFIELDS_H_

namespace T2Protocol
{
   enum T2GhostField
   {
      T2FieldPosition,              ///< a compressed point, world space
      T2FieldYaw,                   ///< readFloat(bits) turns of heading
      T2FieldVelocityHere,          ///< the flag a velocity follows, clear
      T2FieldFlying,                ///< a linear projectile's flying flag: set
                                    ///< for the arms of a flight and of one that
                                    ///< went off in flight, clear for an impact
                                    ///< that was never flying
      T2FieldExploded,              ///< a flying linear projectile's flag that
                                    ///< sets its explosion arm, which carries
                                    ///< where it went off and the surface it hit
      T2FieldSpeed,                 ///< readInt(bits) thirty-seconds of a
      T2FieldDirection,             ///< readNormalVector(10), both of its
      T2FieldTransform,             ///< the first of a MatrixF's 16 floats
      T2FieldAffine,                ///< the first of a position and a quat's
      T2FieldQuatSign,              ///< the flag that negates a quat's w
      T2FieldAxisZSign,             ///< the flag that turns a Z axis around
      T2FieldZAngle,                ///< a raw float of radians about that
                                    ///< axis, which is a heading either way
      T2FieldScale,                 ///< the first of a Point3F's three floats
      T2FieldJetting,               ///< the flag that lights a jet pack
      T2FieldControlledHere,        ///< the flag that ends a controlled body after its arm
      T2FieldRotate,                ///< the flag that spins an item
      T2FieldStatic,                ///< the flag that says it never moves
      T2FieldAtRest,                ///< the flag that says it has stopped
      T2FieldWarp,                  ///< the flag that asks for the position
                                    ///< to be interpolated to, not snapped to
      T2FieldNormalPhi,
      T2FieldNormalTheta,
      T2FieldImpactPhi,
      T2FieldImpactTheta,
      T2FieldPointWords,
      T2FieldVelocityWords,
      T2FieldExplodeWords,
      T2FieldImpactWords,
      T2FieldCurrTick,
      T2FieldBeamTarget,            ///< readInt(bits), the ghost index of
                                    ///  the object a beam has hold of
      T2FieldZapStart,              ///< first of three raw words, the end
                                    ///  of a shock lance's zap at the muzzle
      T2FieldZapEnd,                ///< first of three raw words, the end
                                    ///  the zap reached
      T2FieldZapHit,                ///< the bit after them: whether the zap
                                    ///  reached anything at all
      T2FieldInheritedVel,          ///< the first of a Point3F's three words:
                                    ///< the velocity a missile left with
      T2FieldSeekHere,              ///< the flag that says what follows names
                                    ///< what it is chasing; clear is nothing
      T2FieldSeekObject,            ///< readInt(bits), the ghost index of
                                    ///< what a missile is chasing
      T2FieldSeekPoint,             ///< the first of the three words of the
                                    ///< point it flies at instead
      T2FieldSeekCoasting,          ///< the flag that says its motor has not
                                    ///< lit yet
      T2FieldSourceObject,
      T2FieldSourceSlot,
      T2FieldVehicleObject,
      T2FieldTargetHere,            ///< the flag a target id follows
      T2FieldTarget,                ///< readInt(bits), the target manager's
                                    ///< id for the object
      T2FieldQuickSplash,
      T2FieldImpactHere,            ///< the flag an impact sound follows
      T2FieldImpactSound,           ///< readInt(bits): which sound a player
                                    ///< landing or skiing asks for
      T2FieldActionHere,            ///< the flag an action thread follows
      T2FieldAction,                ///< readInt(bits), an action number
      T2FieldActionHold,            ///< the flag that holds it at its end
      T2FieldActionAtEnd,           ///< the flag that says it has finished
      T2FieldActionFirstPerson,     ///< the flag that plays it in first
                                    ///< person too
      T2FieldActionPosHere,         ///< the flag a thread position follows
      T2FieldActionPos,             ///< readSignedFloat(bits) of the thread
      T2FieldArmHere,               ///< the flag an arm thread follows
      T2FieldArm,                   ///< readInt(bits), the action the arms
                                    ///< hold the weapon in
      T2FieldFieldState,
      T2FieldFieldFade,
      T2FieldZonePoints,
      T2FieldZonePlanes,
      T2FieldZoneEdges,
      T2FieldVelocityMod,
      T2FieldGravityMod,
      T2FieldAppliedForce,
      T2FieldZoneActive,
      T2FieldCloaked,
      T2FieldFading,
      T2FieldFadeVisible,
      T2FieldFadeOut,
      T2FieldFadeTime,
      T2FieldBeamInitial,           ///< the flag that starts a beam's first
                                    ///< body
      T2FieldBeamHit,
      T2FieldBeamWet,
      T2FieldBeamFollow,
      T2FieldBeamLast,              ///< the flag a beam's body ends with:
                                    ///< whether it follows its source on a
                                    ///< first body, whether it hit on any
                                    ///< other
      T2FieldBeamEnergy,            ///< readFloat(bits) of the shot's
                                    ///< strength
      T2FieldPowered,               ///< the flag that says it has power
      T2FieldStaticBlock,           ///< the flag that opens a 10-bit and a 5-bit
                                    ///< raw word before a StaticShape's
                                    ///< transform; never sent, as nothing names
                                    ///< what the words carry
      T2FieldTurretAim,             ///< the flag a turret's aim follows
      T2FieldTurretHeading,
      T2FieldTurretPitch,
      T2FieldTurretActivation,
      T2FieldTurretMounted,         ///< a turret on a vehicle, which sends
                                    ///< its capacitor's share
      T2FieldTurretCapacitor,
      T2FieldTurretControlled,      ///< the controller's own turret, whose
                                    ///< aim goes in its packet data instead

      T2FieldStationObject,         ///< readInt(bits), the ghost index of the
                                    ///< station a station effect plays on

      T2FieldWayPointName,          ///< the name a WayPoint is marked with
      T2FieldWayPointTeam,          ///< readInt(32), the team it is marked for
      T2FieldWayPointHidden,        ///< the flag that stops it being marked

      T2FieldBeaconType,            ///< readInt(2): enemy, friend or vehicle

      T2FieldHeadPitch,             ///< readSignedFloat(bits) of the head's
                                    ///< pitch, a share of maxLookAngle
      T2FieldHeadYaw,               ///< the same for its yaw

      T2FieldTransformHere,         ///< the flag a transform and its scale
                                    ///< follow: set when the body carries one
      T2FieldShapeBaseHere,         ///< the flag over a StaticShape's ShapeBase
                                    ///< body, which every such body carries
      T2FieldUnnamedBlock,          ///< a flag over a block the class never
                                    ///< names, which therefore goes out clear
      T2FieldCloakControlled,       ///< the cloak block's flag for a shape
                                    ///< some client controls
      T2FieldBodyWordsHere,         ///< a flag over a run of words the class
                                    ///< publishes in order: set when it has
                                    ///< published words still to go
      T2FieldEmitterBlock,          ///< the datablock id of the emitter a
                                    ///< ParticleEmissionDummy gives off
      T2FieldBodyStringsHere,       ///< a flag over a run of strings the
                                    ///< class publishes in order: set when it
                                    ///< has published strings still to go
      T2FieldInitialHere,           ///< the flag over a projectile's first
                                    ///< body: set on the initial update only
   };

   inline U32 t2FieldWords(U32 field)
   {
      switch(field)
      {
         case T2FieldTransform:     return 16;
         case T2FieldAffine:        return 6;
         case T2FieldScale:         return 3;
         case T2FieldPointWords:    return 3;
         case T2FieldVelocityWords: return 3;
         case T2FieldExplodeWords:  return 3;
         case T2FieldImpactWords:   return 3;
         case T2FieldAppliedForce:  return 3;
         case T2FieldInheritedVel:  return 3;
         case T2FieldSeekPoint:     return 3;
         default:                   return 0;
      }
   }

   struct T2GhostFieldRow
   {
      const char   *cls;
      S16           node;
      U8            op;
      U8            bits;
      T2GhostField  field;
   };

   static const T2GhostFieldRow sT2GhostFields[] =
   {
      { "Player", 25, OpPoint, 0,  T2FieldPosition     },
      { "Player", 24, OpFlag,  1,  T2FieldVelocityHere },
      { "Player", 23, OpRaw,   13, T2FieldSpeed        },
      { "Player", 22, OpRaw,   21, T2FieldDirection    },
   // Between the velocity and the yaw, the head (0x005db8c3).
      { "Player", 21, OpRaw,   6,  T2FieldHeadPitch    },
      { "Player", 20, OpRaw,   6,  T2FieldHeadYaw      },
      { "Player", 19, OpRaw,   7,  T2FieldYaw          },

      { "Player", 26, OpFlag,  1,  T2FieldJetting      },
      { "Player", 32, OpFlag,  1,  T2FieldControlledHere },

   // The impact sound, which the body opens with (0x005db328): none, a
   // landing or a ski scrape, which playImpactSound sounds against whatever
   // is under the player's feet.
      { "Player", 44, OpFlag,  1,  T2FieldImpactHere        },
      { "Player", 43, OpRaw,   3,  T2FieldImpactSound       },

   // The action thread Player::unpackUpdate reads after the impact sound:
   // the action, then hold, atEnd and firstPerson, then the thread's
   // position only when it has not finished.
      { "Player", 42, OpFlag,  1,  T2FieldActionHere        },
      { "Player", 41, OpRaw,   8,  T2FieldAction            },
      { "Player", 40, OpFlag,  1,  T2FieldActionHold        },
      { "Player", 39, OpFlag,  1,  T2FieldActionAtEnd       },
      { "Player", 38, OpFlag,  1,  T2FieldActionFirstPerson },
      { "Player", 35, OpFlag,  1,  T2FieldActionFirstPerson },
      { "Player", 37, OpFlag,  1,  T2FieldActionPosHere     },
      { "Player", 36, OpRaw,   6,  T2FieldActionPos         },

   // The arm thread, which the action thread is read after: a flag and the
   // eight bits Player::packUpdate writes the action at (0x005daff9).
      { "Player", 34, OpFlag,  1,  T2FieldArmHere           },
      { "Player", 33, OpRaw,   8,  T2FieldArm               },

   // ShapeBase's cloak block (CloakMask, 0x40), inside the group flag at 64:
   // flag 63 for the block, then whether it is cloaked (0x005ef937), then the
   // controlled flag and the fade.
      { "Player", 62, OpFlag,  1,  T2FieldCloaked           },
      { "Player", 61, OpFlag,  1,  T2FieldCloakControlled   },
   // After the controlled flag at 61, the fade (0x005ef9b6): whether one has
   // begun; if not, whether the shape shows at all; if so, whether it goes
   // out and over how long.
      { "Player", 60, OpFlag,  1,  T2FieldFading            },
      { "Player", 59, OpFlag,  1,  T2FieldFadeVisible       },
      { "Player", 58, OpFlag,  1,  T2FieldFadeOut           },
      { "Player", 57, OpRaw,  32,  T2FieldFadeTime          },

   // The tail Item::unpackUpdate adds to ShapeBase's body: what the item is,
      { "Item", 21, OpFlag,  1, T2FieldRotate        },
      { "Item", 20, OpFlag,  1, T2FieldStatic        },
      { "Item", 17, OpRaw,  32, T2FieldScale         },
      { "Item", 13, OpInt,  10, T2FieldSourceObject  },
      { "Item", 11, OpFlag,  1, T2FieldAxisZSign     },
      { "Item", 10, OpRaw,  32, T2FieldZAngle        },
      { "Item",  8, OpRaw,  32, T2FieldPointWords    },
      { "Item",  5, OpFlag,  1, T2FieldAtRest        },
      { "Item",  4, OpRaw,  32, T2FieldVelocityWords },
      { "Item",  1, OpFlag,  1, T2FieldWarp          },

      { "InteriorInstance",      11, OpRaw, 32, T2FieldTransform },
      { "InteriorInstance",      27, OpRaw, 32, T2FieldScale     },
      { "InteriorInstance",      33, OpRaw, 32, T2FieldTransform },
      { "InteriorInstance",      49, OpRaw, 32, T2FieldScale     },
   // The flags an interior's body is walked through. Node 1 gates the
   // transform of a later body; nodes 3, 4, 6 and 7 gate blocks an interior
   // never names (a string, and the datablock ids, which it does not have).
      { "InteriorInstance",       1, OpFlag, 1, T2FieldTransformHere },
      { "InteriorInstance",       3, OpFlag, 1, T2FieldUnnamedBlock  },
      { "InteriorInstance",       4, OpFlag, 1, T2FieldUnnamedBlock  },
      { "InteriorInstance",       6, OpFlag, 1, T2FieldUnnamedBlock  },
      { "InteriorInstance",       7, OpFlag, 1, T2FieldUnnamedBlock  },

      { "TSStatic",               0, OpRaw, 32, T2FieldTransform },
      { "TSStatic",              16, OpRaw, 32, T2FieldScale     },

      { "ParticleEmissionDummy",  2, OpRaw, 32, T2FieldTransform },
      { "ParticleEmissionDummy", 18, OpRaw, 32, T2FieldScale     },
   // HH: Added for Tribes 2 compatibility. After the scale, a flag and the
   // emitter's datablock id, which a retail server sends on the first body.
      { "ParticleEmissionDummy", 23, OpDataBlockId, 11, T2FieldEmitterBlock },

   // PhysicalZone::unpackUpdate (0x0068b290): under the initial mask the
   // transform, the scale, the polyhedron's three runs, the two mods and the
   // force; then, on every body, the active flag.
      { "PhysicalZone",          42, OpRaw,   32, T2FieldTransform    },
      { "PhysicalZone",          26, OpRaw,   32, T2FieldScale        },
      { "PhysicalZone",          23, OpCount, 32, T2FieldZonePoints   },
      { "PhysicalZone",          18, OpCount, 32, T2FieldZonePlanes   },
      { "PhysicalZone",          12, OpCount, 32, T2FieldZoneEdges    },
      { "PhysicalZone",           6, OpRaw,   32, T2FieldVelocityMod  },
      { "PhysicalZone",           5, OpRaw,   32, T2FieldGravityMod   },
      { "PhysicalZone",           4, OpRaw,   32, T2FieldAppliedForce },
      { "PhysicalZone",           1, OpFlag,   1, T2FieldZoneActive   },

      { "VehicleBlocker",         0, OpRaw, 32, T2FieldTransform },

      { "StaticShape",           11, OpRaw,  32, T2FieldAffine   },
      { "StaticShape",            5, OpFlag,  1, T2FieldQuatSign },
      { "StaticShape",            4, OpRaw,  32, T2FieldScale    },

   // StaticShape's ShapeBase body is opened by node 193, which is set on every
   // body. Its tail, read after that body: the block that is never sent, the
   // transform, then the power as a bare flag on every body.
      { "StaticShape",          193, OpFlag,  1, T2FieldShapeBaseHere },
      { "StaticShape",           15, OpFlag,  1, T2FieldStaticBlock },
      { "StaticShape",            1, OpFlag,  1, T2FieldPowered     },

      { "ScopeAlwaysShape",       6, OpRaw,  32, T2FieldAffine   },
      { "ScopeAlwaysShape",      12, OpFlag,  1, T2FieldQuatSign },
      { "ScopeAlwaysShape",      13, OpRaw,  32, T2FieldScale    },

      { "BeaconObject",           8, OpRaw,  32, T2FieldAffine   },
      { "BeaconObject",          14, OpFlag,  1, T2FieldQuatSign },
      { "BeaconObject",          15, OpRaw,  32, T2FieldScale    },

   // GameBase's target, which is the team the beacon marks for.
      { "BeaconObject",        1041, OpFlag,  1, T2FieldTargetHere },
      { "BeaconObject",        1044, OpReadBr, 9, T2FieldTarget    },

   // BeaconObject::unpackUpdate (0x006a3ae0), after StaticShape's body: a
   // flag and then the beacon's type.
      { "BeaconObject",           7, OpSelect, 2, T2FieldBeaconType },

      { "Turret",                18, OpRaw,  32, T2FieldAffine   },
      { "Turret",                12, OpFlag,  1, T2FieldQuatSign },
      { "Turret",                11, OpRaw,  32, T2FieldScale    },

   // Turret::unpackUpdate (0x00655f60), after StaticShape's power: the
   // capacitor and the flag that sends its controller the aim in packet
   // data instead, then the aim itself (0x00658010).
      { "Turret",                 8, OpFlag,  1, T2FieldPowered          },
      { "Turret",                 7, OpFlag,  1, T2FieldTurretMounted    },
      { "Turret",                 6, OpRaw,   8, T2FieldTurretCapacitor  },
      { "Turret",                 5, OpFlag,  1, T2FieldTurretControlled },
      { "Turret",                 4, OpFlag,  1, T2FieldTurretAim        },
      { "Turret",                 3, OpRaw,  10, T2FieldTurretHeading    },
      { "Turret",                 2, OpRaw,  10, T2FieldTurretPitch      },
      { "Turret",                 1, OpRaw,   8, T2FieldTurretActivation },

      { "MissionMarker",         10, OpRaw,  32, T2FieldAffine   },
      { "MissionMarker",          4, OpFlag,  1, T2FieldQuatSign },
      { "MissionMarker",          3, OpRaw,  32, T2FieldScale    },

      { "WayPoint",              16, OpRaw,  32, T2FieldAffine   },
      { "WayPoint",               5, OpString, 0, T2FieldWayPointName   },
      { "WayPoint",               3, OpInt,  32, T2FieldWayPointTeam   },
      { "WayPoint",               1, OpFlag,  1, T2FieldWayPointHidden },
      { "WayPoint",              10, OpFlag,  1, T2FieldQuatSign },
      { "WayPoint",               9, OpRaw,  32, T2FieldScale    },

      { "SpawnSphere",           15, OpRaw,  32, T2FieldAffine   },
      { "SpawnSphere",            9, OpFlag,  1, T2FieldQuatSign },
      { "SpawnSphere",            8, OpRaw,  32, T2FieldScale    },

      { "AIObjective",            6, OpRaw,  32, T2FieldAffine   },
      { "AIObjective",           12, OpFlag,  1, T2FieldQuatSign },
      { "AIObjective",           13, OpRaw,  32, T2FieldScale    },

      { "ForceFieldBare",         8, OpRaw,  32, T2FieldAffine   },
      { "ForceFieldBare",        14, OpFlag,  1, T2FieldQuatSign },
      { "ForceFieldBare",        15, OpRaw,  32, T2FieldScale    },

   // GameBase's target, which is the team the field lets through, and the
   // state ForceFieldBare::packUpdate (0x00676bf0) sends under its 0x10 mask.
      { "ForceFieldBare",        18, OpFlag,  1, T2FieldTargetHere },
      { "ForceFieldBare",        19, OpReadBr, 9, T2FieldTarget    },
      { "ForceFieldBare",         6, OpSelect, 2, T2FieldFieldState },
      { "ForceFieldBare",         7, OpRaw,  32, T2FieldFieldFade  },

      { "WaterBlock",             0, OpRaw,  32, T2FieldAffine   },
      { "WaterBlock",             6, OpFlag,  1, T2FieldQuatSign },
      { "WaterBlock",             7, OpRaw,  32, T2FieldScale    },

      { "AudioEmitter",         150, OpRaw,  32, T2FieldAffine   },
      { "AudioEmitter",         156, OpFlag,  1, T2FieldQuatSign },

   // StationFXVehicle::unpackUpdate (0x0069eea0): under the initial mask, a
   // flag and then the station's ghost index.
      { "StationFXVehicle",       5, OpInt,  11, T2FieldStationObject },
   // StationFXPersonal::unpackUpdate (0x0069c970), the same.
      { "StationFXPersonal",      5, OpInt,  11, T2FieldStationObject },

#define T2_LINEAR_PROJECTILE_FIELDS( cls )                             \
      { cls, 23, OpFlag,         1,  T2FieldFlying       },            \
      { cls, 22, OpFlag,         1,  T2FieldExploded     },            \
      { cls, 17, OpPoint,        0,  T2FieldPosition     },            \
      { cls, 16, OpSignedFloat, 15,  T2FieldNormalPhi    },            \
      { cls, 15, OpSignedFloat, 14,  T2FieldNormalTheta  },            \
      { cls, 14, OpInt,          9,  T2FieldCurrTick     },            \
      { cls, 12, OpInt,         10,  T2FieldSourceObject },            \
      { cls, 11, OpInt,          3,  T2FieldSourceSlot   },            \
      { cls,  5, OpInt,         10,  T2FieldVehicleObject},            \
      { cls, 21, OpPoint,        0,  T2FieldPosition     },            \
      { cls, 20, OpSignedFloat, 15,  T2FieldImpactPhi    },            \
      { cls, 19, OpSignedFloat, 14,  T2FieldImpactTheta  },            \
      { cls,  4, OpPoint,        0,  T2FieldPosition     },            \
      { cls,  3, OpSignedFloat, 15,  T2FieldImpactPhi    },            \
      { cls,  2, OpSignedFloat, 14,  T2FieldImpactTheta  },

      T2_LINEAR_PROJECTILE_FIELDS( "LinearProjectile"      )
      T2_LINEAR_PROJECTILE_FIELDS( "LinearFlareProjectile" )
      T2_LINEAR_PROJECTILE_FIELDS( "TracerProjectile"      )

#undef T2_LINEAR_PROJECTILE_FIELDS

   // GrenadeProjectile::unpackUpdate and its family's. Node 35 opens the
   // first body; a later one is a bounce (node 14) or the detonation.
#define T2_GRENADE_PROJECTILE_FIELDS( cls )                            \
      { cls, 35, OpFlag, 1, T2FieldInitialHere   },                    \
      { cls, 34, OpRaw, 32, T2FieldPointWords    },                    \
      { cls, 31, OpRaw, 32, T2FieldVelocityWords },                    \
      { cls, 28, OpInt, 12, T2FieldCurrTick      },                    \
      { cls, 27, OpFlag, 1, T2FieldQuickSplash   },                    \
      { cls, 25, OpRaw, 32, T2FieldExplodeWords  },                    \
      { cls, 22, OpRaw, 32, T2FieldImpactWords   },                    \
      { cls, 18, OpInt, 11, T2FieldSourceObject  },                    \
      { cls, 17, OpInt,  3, T2FieldSourceSlot    },                    \
      { cls, 15, OpInt, 11, T2FieldVehicleObject },                    \
      { cls, 13, OpRaw, 32, T2FieldPointWords    },                    \
      { cls, 10, OpRaw, 32, T2FieldVelocityWords },                    \
      { cls,  6, OpRaw, 32, T2FieldExplodeWords  },                    \
      { cls,  3, OpRaw, 32, T2FieldImpactWords   },

      T2_GRENADE_PROJECTILE_FIELDS( "GrenadeProjectile" )
      T2_GRENADE_PROJECTILE_FIELDS( "EnergyProjectile"  )
      T2_GRENADE_PROJECTILE_FIELDS( "FlareProjectile"   )
      T2_GRENADE_PROJECTILE_FIELDS( "BombProjectile"    )

#undef T2_GRENADE_PROJECTILE_FIELDS

   // SeekerProjectile::unpackUpdate (0x0063c010). An initial body carries the
   // whole launch -- where it is, how fast, and the share of its source's
   // velocity its motor works on top of -- then the source, then what it is
   // chasing, then whether its motor has lit. Every later body is either the
   // detonation or the flight again, and what it is chasing can change on
   // any of them.
      { "SeekerProjectile", 39, OpFlag,  1, T2FieldInitialHere   },
      { "SeekerProjectile", 38, OpRaw,  32, T2FieldPointWords    },
      { "SeekerProjectile", 35, OpRaw,  32, T2FieldVelocityWords },
      { "SeekerProjectile", 32, OpRaw,  32, T2FieldInheritedVel  },
      { "SeekerProjectile", 28, OpInt,  11, T2FieldSourceObject  },
      { "SeekerProjectile", 27, OpInt,   3, T2FieldSourceSlot    },
      { "SeekerProjectile", 26, OpFlag,  1, T2FieldSeekHere      },
      { "SeekerProjectile", 24, OpInt,  11, T2FieldSeekObject    },
      { "SeekerProjectile", 23, OpRaw,  32, T2FieldSeekPoint     },
      { "SeekerProjectile", 20, OpFlag,  1, T2FieldSeekCoasting  },

      { "SeekerProjectile", 18, OpRaw,  32, T2FieldExplodeWords  },
      { "SeekerProjectile", 15, OpRaw,  32, T2FieldImpactWords   },
      { "SeekerProjectile", 12, OpRaw,  32, T2FieldPointWords    },
      { "SeekerProjectile",  9, OpRaw,  32, T2FieldVelocityWords },
      { "SeekerProjectile",  6, OpFlag,  1, T2FieldSeekHere      },
      { "SeekerProjectile",  4, OpInt,  11, T2FieldSeekObject    },
      { "SeekerProjectile",  3, OpRaw,  32, T2FieldSeekPoint     },

   // SniperProjectile::unpackUpdate (0x00643aa0) and TargetProjectile's
   // (0x00649c70) share every body after the first: the source, or failing
   // one the start, then the end and whether it hit.
#define T2_BEAM_PROJECTILE_FIELDS( cls )                               \
      { cls,  2, OpFlag,    1, T2FieldBeamInitial   },                 \
      { cls,  4, OpRaw,    32, T2FieldPointWords    },                 \
      { cls,  7, OpRaw,    32, T2FieldExplodeWords  },                 \
      { cls, 10, OpFlag,    1, T2FieldBeamLast      },                 \
      { cls, 12, OpInt,    11, T2FieldSourceObject  },                 \
      { cls, 13, OpSelect,  3, T2FieldSourceSlot    },                 \
      { cls, 14, OpFlag,    1, T2FieldBeamFollow    },

   // HH: Added for Tribes 2 compatibility. FireballAtmosphere::packUpdate
   // (0x0069b5a0) writes a flag for the initial body, then nine floats behind
   // it: dropRadius, dropsPerMinute, maxDropAngle, minDropAngle,
   // startVelocity, dropHeight and dropDir.
      { "FireballAtmosphere", 2, OpFlag,   1, T2FieldBodyWordsHere },

   // HH: Added for Tribes 2 compatibility. Sun::packUpdate (0x5b13d0): a
   // flag over the five flare textures, then UpdateMask's flag over nineteen
   // raw floats.
      { "Sun", 0, OpFlag,   1, T2FieldBodyStringsHere },
      { "Sun", 1, OpFlag,   1, T2FieldBodyWordsHere   },

   // HH: Added for Tribes 2 compatibility. Camera::packUpdate (0x005cc7e6):
   // a flag set for the controlling connection after its first body, which
   // ends the body, then MoveMask's flag over five raw floats.
      { "Camera", 7, OpFlag,   1, T2FieldControlledHere },
      { "Camera", 6, OpFlag,   1, T2FieldBodyWordsHere  },

   // RepairProjectile's eleven nodes: GameBase's datablock at 10, its target
   // at 9, then RepairProjectile::packUpdate's (0x006453f0): a flag for the
   // initial body at 2, a flag at 4 set when the connection has ghosted both
   // ends, then the source, the slot the beam leaves by and the object being
   // held, whatever the slot.
      { "RepairProjectile",  2, OpFlag,    1, T2FieldBeamInitial  },
      { "RepairProjectile",  9, OpReadBr,  9, T2FieldTarget       },
      { "RepairProjectile",  5, OpInt,    11, T2FieldSourceObject },
      { "RepairProjectile",  6, OpSelect,  3, T2FieldSourceSlot   },
      { "RepairProjectile",  7, OpInt,    11, T2FieldBeamTarget   },

   // ELFProjectile's body is the same eleven nodes.
      { "ShockLanceProjectile", 17, OpReadBr,  9, T2FieldTarget       },
      { "ShockLanceProjectile", 13, OpInt,    11, T2FieldSourceObject },
      { "ShockLanceProjectile", 14, OpSelect,  3, T2FieldSourceSlot   },
      { "ShockLanceProjectile",  5, OpRaw,    32, T2FieldZapStart     },
      { "ShockLanceProjectile",  8, OpRaw,    32, T2FieldZapEnd       },
      { "ShockLanceProjectile", 11, OpFlag,    1, T2FieldZapHit       },

   // HH: Modified for Tribes 2 compatibility. ELFProjectile::packUpdate
   // (0x0064d360): node 2 is set while the beam has both ends, on every body.
      { "ELFProjectile",  2, OpFlag,    1, T2FieldBeamInitial  },
      { "ELFProjectile",  9, OpReadBr,  9, T2FieldTarget       },
      { "ELFProjectile",  5, OpInt,    11, T2FieldSourceObject },
      { "ELFProjectile",  6, OpSelect,  3, T2FieldSourceSlot   },
      { "ELFProjectile",  7, OpInt,    11, T2FieldBeamTarget   },

      T2_BEAM_PROJECTILE_FIELDS( "SniperProjectile" )
      T2_BEAM_PROJECTILE_FIELDS( "TargetProjectile" )

#undef T2_BEAM_PROJECTILE_FIELDS

   // A first body, which for a sniper shot leads with its strength.
      { "SniperProjectile", 15, OpFloat,   7, T2FieldBeamEnergy    },
      { "SniperProjectile", 16, OpRaw,    32, T2FieldPointWords    },
      { "SniperProjectile", 19, OpRaw,    32, T2FieldExplodeWords  },
      { "SniperProjectile", 22, OpFlag,    1, T2FieldBeamHit       },
      { "SniperProjectile", 23, OpFlag,    1, T2FieldBeamWet       },
      { "SniperProjectile", 25, OpInt,    11, T2FieldSourceObject  },
      { "SniperProjectile", 26, OpSelect,  3, T2FieldSourceSlot    },

      { "TargetProjectile", 15, OpRaw,    32, T2FieldPointWords    },
      { "TargetProjectile", 18, OpRaw,    32, T2FieldExplodeWords  },
      { "TargetProjectile", 21, OpFlag,    1, T2FieldBeamHit       },
      { "TargetProjectile", 23, OpInt,    11, T2FieldSourceObject  },
      { "TargetProjectile", 24, OpSelect,  3, T2FieldSourceSlot    },
   };
}

#endif
